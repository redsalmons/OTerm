// Run the real purchase manager and wx event loop with local StoreKit/HTTP doubles.
#include "AccountHttp.h"
#include "DeviceConfig.h"
#include "IapPurchase.h"
#include "License.h"
#include <wx/app.h>
#include <wx/timer.h>
#include <atomic>
#include <cassert>
#include <functional>
#include <thread>

static int finishes = 0;
static std::atomic<int> verifications{0}, profiles{0}, lookups{0};
static void (*update)();
static int recoveries = 0, restores = 0;
static std::function<void()> delayed;

extern "C" void oterm_iap_watch(const char*, void (*notify)()) { update = notify; }
extern "C" void oterm_iap_finish(uint64_t id) {
    assert(id == 42 && License::Instance().Key() == "delivered");
    ++finishes;
}
extern "C" void oterm_iap_purchase(const char*, const char*, int mode, void* context,
                                    void (*callback)(int, uint64_t, const char*, void*)) {
    if (mode == 2) ++recoveries;
    if (mode == 1 && ++restores == 2) {
        delayed = [=] { callback(0, 42, "sample", context); };
        return;
    }
    const bool missing = mode != 0 && verifications == 0;
    std::thread([=] {
        std::this_thread::sleep_for(std::chrono::milliseconds(130));
        if (missing) callback(8, 0, nullptr, context);
        else callback(0, 42, "sample", context);
    }).detach();
}
std::string DeviceConfig::LoadCredential(const std::string&) { return {}; }
bool DeviceConfig::StoreCredential(const std::string&, const std::string&) { return true; }
License::License() = default;
License& License::Instance() { static License license; return license; }
License::Info License::GetInfo() const { return m_info; }
std::string License::Key() const { return m_key; }
bool License::Pro() const { return m_key == "delivered"; }
bool License::SetSandbox(const std::string&, int64_t) { return true; }
std::string License::SandboxTicket() const { return {}; }
bool License::Set(const std::string& key, const std::string&, const std::string&, std::string&) {
    m_key = key;
    return true;
}
SyncHttpClient::Response AccountRequest(const std::string& path, const std::string& body,
                                        const std::string& session) {
    assert(session == "account");
    if (path == "/api/v1/iap/account") {
        ++lookups;
        return {200, R"({"account_token":"mock"})"};
    }
    if (path == "/api/v1/iap/verify") {
        assert(body == R"({"signedTransaction":"sample"})");
        if (++verifications == 1) return {503, "{}"};
        return {200, R"({"accepted":true})"};
    }
    assert(path == "/api/v1/me");
    if (++profiles == 1) return {200, R"({"pro":false})"};
    return {200, R"({"id":"owner","pro":true,"key":"delivered"})"};
}

class Probe final : public wxAppConsole {
    wxTimer timeout;
    wxTimer afterStartup;
    int stage = 0;
    int visibleSteps = 0;
public:
    bool OnInit() override {
        timeout.SetOwner(this);
        afterStartup.SetOwner(this);
        Bind(wxEVT_TIMER, [](wxTimerEvent&) { std::abort(); }, timeout.GetId());
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            assert(recoveries == 1 && stage == 0 && visibleSteps == 0 && !Iap::Current().busy);
            Iap::Start(Iap::Action::Restore);
        }, afterStartup.GetId());
        timeout.StartOnce(45000);
        Iap::Initialize();
        Iap::Observe([this](Iap::State state) {
            if (state.busy) {
                ++visibleSteps;
                return;
            }
            CallAfter([this, state] {
                switch (++stage) {
                case 1:
                    assert(std::string(state.message) == "No purchases to restore.");
                    Iap::Start(Iap::Action::Restore);
                    break;
                case 2:
                    assert(std::string(state.message) == "Restore timed out. Please try again.");
                    assert(!finishes && !verifications);
                    update();
                    assert(!Iap::Current().busy);
                    Iap::Start(Iap::Action::Buy);
                    delayed();
                    break;
                case 3:
                    assert(!finishes && state.awaitingDelivery && verifications == 1);
                    Iap::Start(Iap::Action::Restore);
                    break;
                case 4:
                    assert(finishes == 1 && profiles == 2 && !state.awaitingDelivery);
                    visibleSteps = 0;
                    update();
                    break;
                case 5:
                    assert(finishes == 2 && profiles == 3 && state.refresh && visibleSteps == 0);
                    assert(lookups == 1);
                    Iap::Start(Iap::Action::Buy);
                    assert(!Iap::Current().busy && visibleSteps == 0);
                    ExitMainLoop();
                }
            });
        });
        Iap::SetSession("account");
        afterStartup.StartOnce(1000);
        return true;
    }
    int OnExit() override {
        Iap::Shutdown();
        return stage == 5 ? 0 : 1;
    }
};
wxIMPLEMENT_APP_CONSOLE(Probe);
