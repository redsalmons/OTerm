#include "IapPurchase.h"
#include "AccountHttp.h"
#include "AccountCache.h"
#include "License.h"
#include "LicenseIssuer.h"
#include <nlohmann/json.hpp>
#include <os/log.h>
#include <wx/timer.h>
#include <chrono>
#include <memory>
#include <thread>
#include <utility>

extern "C" void oterm_iap_purchase(const char*, const char*, int, void*,
                                   void (*)(int, uint64_t, const char*, void*));
extern "C" void oterm_iap_finish(uint64_t);
extern "C" void oterm_iap_watch(const char*, void (*)());

namespace Iap {
namespace {
using json = nlohmann::json;
using Response = SyncHttpClient::Response;

std::future<IapResult> Store(Action action, const std::string& token) {
    auto ctx = std::make_unique<std::promise<IapResult>>();
    auto result = ctx->get_future();
    oterm_iap_purchase(OTERM_APPLE_PRODUCT_ID, token.c_str(), static_cast<int>(action), ctx.release(),
        [](int status, uint64_t id, const char* jws, void* raw) {
            std::unique_ptr<std::promise<IapResult>> promise(
                static_cast<std::promise<IapResult>*>(raw));
            promise->set_value({status, id, jws ? jws : ""});
        });
    return result;
}

// App-owned, not dialog-owned: closing the account panel cannot lose a purchase.
class Manager final : public wxTimer {
    enum class Phase { Account, StoreKit, Verify, Profile, Retry };
    Phase phase = Phase::Account;
    Action action = Action::Recover;
    std::future<Response> http;
    std::future<IapResult> store;
    std::string accountToken;
    uint64_t transaction = 0;
    int retries = 0;
    bool changed = false;
    bool running = false;
    std::chrono::steady_clock::time_point restoreDeadline;

    void Trace(const char* stage, int code = 0) const {
        const char* mode = action == Action::Buy ? "buy" :
                           action == Action::Restore ? "restore" : "recover";
        os_log(OS_LOG_DEFAULT, "OceanTerm IAP %{public}s %{public}s code=%{public}d",
               mode, stage, code);
    }

    void Publish(State next) {
        // A background reconciliation owns the timer, never the panel.
        if (action == Action::Recover && !next.refresh) return;
        state = next;
        if (observer) observer(next);
    }

    void End(const char* message, bool refresh = false, bool sessionExpired = false) {
        Stop();
        running = false;
        Trace(message);
        Publish({message, false, refresh, transaction != 0, sessionExpired});
        if (std::exchange(changed, false)) Begin(Action::Recover);
    }

    void Request(Phase next, std::string path, std::string body = {}) {
        phase = next;
        Trace(path.c_str());
        std::packaged_task<Response()> task([path, body, token = session] {
            return AccountRequest(path, body, token);
        });
        http = task.get_future();
        std::thread(std::move(task)).detach();
        Start(100);
    }

    void Purchased(const IapResult& r) {
        Trace("StoreKit result", r.status);
        switch (r.status) {
        case IapResult::Cancelled: return End("Purchase cancelled.");
        case IapResult::Pending: return End("Purchase pending approval.");
        case IapResult::NoProduct: return End("Product unavailable.");
        case IapResult::WrongAccount:
            if (action == Action::Recover) return End("Account mismatch");
            return End("This purchase belongs to another OceanTerm account.");
        case IapResult::NotFound: {
            const bool hadSandbox = !License::Instance().SandboxTicket().empty();
            transaction = 0;
            License::Instance().SetSandbox("", 0);
            if (action == Action::Restore) return End("No purchases to restore.");
            return End("No purchases to restore.", hadSandbox || state.awaitingDelivery);
        }
        case IapResult::Ok: break;
        default: return End("Purchase failed. Please retry.");
        }
        transaction = r.transaction;
        Publish({"Verifying purchase...", true});
        Request(Phase::Verify, "/api/v1/iap/verify", json{{"signedTransaction", r.jws}}.dump());
    }

    void Delivered() {
        const auto id = std::exchange(transaction, 0);
        End("OceanTerm Pro is active on this account.", true);
        oterm_iap_finish(id);
    }

    void QueryStore() {
        phase = Phase::StoreKit;
        Trace("StoreKit query");
        store = Store(action, accountToken);
        restoreDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        Publish({action == Action::Buy ? "Complete the purchase in the App Store sheet." :
                                         "Restoring purchases...", true});
        Start(100);
    }

    void Received(const Response& response) {
        Trace("HTTP response", response.status);
        const auto data = json::parse(response.body, nullptr, false);
        if (response.status != 200 || !data.is_object()) {
            const auto error = data.is_object() ? data.value("error", "") : "";
            if (error == "account_mismatch" || error == "transaction_bound") {
                accountToken.clear();
                return End("This purchase belongs to another OceanTerm account.");
            }
            if (response.status == 401) {
                accountToken.clear();
                return End("Session expired. Sign in again.", false, true);
            }
            if (error == "sandbox_disabled") return End("Sandbox purchases are not enabled on this server.");
            if (error == "sandbox_expired") {
                License::Instance().SetSandbox("", 0);
                return End("Sandbox test access has expired or was revoked.");
            }
            return End(transaction ? "Purchase not verified. Try Restore Purchases." : AccountFailure(response));
        }
        if (phase == Phase::Account) {
            accountToken = data.at("account_token").get<std::string>();
            QueryStore();
        } else if (phase == Phase::Verify) {
            if (!data.at("accepted").get<bool>()) return End("Purchase not verified. Try Restore Purchases.");
            if (data.value("environment", "") == "Sandbox") {
                auto ticket = data.at("ticket").get<std::string>();
                if (ticket.empty() || !License::Instance().SetSandbox(ticket, data.at("expires_at").get<int64_t>()))
                    return End("License activation failed.");
                return Delivered();
            }
            Publish({"Activating Pro...", true});
            Request(Phase::Profile, "/api/v1/me");
        } else if (!data.at("pro").get<bool>()) {
            if (++retries > 8) return End("Activation pending. Refresh later or restore purchases.");
            phase = Phase::Retry;
            StartOnce(retries <= 3 ? 2000 : 12000);
        } else {
            auto& license = License::Instance();
            std::string error;
            auto key = data.at("key").get<std::string>();
            if (license.Key() != key && !license.Set(key, data.at("id").get<std::string>(), session, error))
                return End("License activation failed.");
            const auto saved = AccountCache::Load();
            const auto lid = license.GetInfo().lid;
            if (saved.token != session || saved.lid != lid)
                AccountCache{session, lid, data.value("email", json()).is_string()
                    ? data.at("email").get<std::string>() : data.at("id").get<std::string>()}.Save();
            Delivered();
        }
    }

    void Notify() override {
        using namespace std::chrono_literals;
        if (!running) return;
        try {
            if (phase == Phase::Retry) return Request(Phase::Profile, "/api/v1/me");
            if (phase == Phase::StoreKit) {
                if (store.wait_for(0s) != std::future_status::ready) {
                    if (action != Action::Buy && std::chrono::steady_clock::now() >= restoreDeadline) {
                        // Swift still owns its promise. A late callback cannot affect the next request.
                        store = {};
                        End("Restore timed out. Please try again.");
                    }
                    return;
                }
                Stop();
                return Purchased(store.get());
            }
            if (http.wait_for(0s) != std::future_status::ready) return;
            Stop();
            Received(http.get());
        } catch (const std::exception&) {
            End("Invalid account response.");
        }
    }

public:
    std::string session;
    State state;
    std::function<void(State)> observer;

    void Begin(Action next) {
        if (session.empty()) return;
        if (next == Action::Buy && License::Instance().Pro()) return;
        if (running) {
            if (next == Action::Recover) {
                changed = true;
                return;
            }
            if (action != Action::Recover) return;
            if (phase == Phase::Account) {
                // The pending account lookup serves either action in this session.
                action = next;
                Publish({next == Action::Buy ? "Preparing purchase..." : "Restoring purchases...", true});
                return;
            }
            // The user takes priority. Both detached tasks complete into their
            // own promises; dropping the futures never blocks the GUI thread.
            Stop();
            http = {};
            store = {};
            Trace("superseded");
        }
        running = true;
        action = next;
        retries = 0;
        if (!accountToken.empty()) return QueryStore();
        Publish({next == Action::Buy ? "Preparing purchase..." : "Restoring purchases...", true});
        Request(Phase::Account, "/api/v1/iap/account");
    }
};
std::unique_ptr<Manager> manager;
}

void Initialize() {
    manager = std::make_unique<Manager>();
    oterm_iap_watch(OTERM_APPLE_PRODUCT_ID, [] {
        if (manager) manager->Begin(Action::Recover);
    });
    SetSession(AccountCache::Load().token);
}
void Shutdown() { manager.reset(); }
void SetSession(const std::string& session) {
    if (manager->session == session) return;
    auto observer = std::move(manager->observer);
    manager = std::make_unique<Manager>();
    manager->observer = std::move(observer);
    manager->session = session;
    License::Instance().SetSandbox("", 0);
    if (!session.empty()) manager->Begin(Action::Recover);
}
void Start(Action action) { manager->Begin(action); }
State Current() { return manager->state; }
void Observe(std::function<void(State)> observer) { manager->observer = std::move(observer); }
std::future<IapResult> Price() { return Store(Action::Price, ""); }
}
