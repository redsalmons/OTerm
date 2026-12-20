#include "AccountPanel.h"
#include "AccountHttp.h"
#include "DeviceConfig.h"
#include "License.h"
#include "LicenseIssuer.h"
#include "TranslationHelper.h"
#ifdef __APPLE__
#include "AppleSignIn.h"
#endif
#ifdef OTERM_APPLE_IAP
#include "IapPurchase.h"
#endif
#include <nlohmann/json.hpp>
#include <wx/weakref.h>
#include <chrono>
#include <future>
#include <thread>
#include <utility>

#ifndef OTERM_GITHUB_CLIENT_ID
#define OTERM_GITHUB_CLIENT_ID ""
#endif
#ifndef OTERM_APPLE_PRODUCT_ID
#define OTERM_APPLE_PRODUCT_ID ""
#endif

namespace {
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using Response = SyncHttpClient::Response;
const std::string clientId = OTERM_GITHUB_CLIENT_ID;
const std::string vaultKey = std::string("account:") + kAccountOrigin;
std::string session, accountLid;

wxString tr(const char* text) { return TranslationHelper::Tr(text); }

class AccountPanel final : public wxPanel {
    wxTimer timer{this};
    wxStaticText* status;
    wxTextCtrl* code;
    wxButton *github, *apple, *purchase, *refresh, *logout, *cancel;
    std::future<Response> pending;
    std::function<void(const json&)> success;
#ifdef OTERM_APPLE_IAP
    std::future<IapResult> iapPending;
    std::function<void(const IapResult&)> iapDone;
#endif
    std::string deviceCode;
    std::string appleState;
    Clock::time_point deadline;
    int interval = 5;
    bool appleEnabled = false;
    bool iapEnabled = false;
    bool isPro = false;
    bool loaded = false;

    void ShowState(const wxString& message, bool busy = false) {
        status->SetLabelText(message);
        status->Wrap(380);
        bool login = session.empty() && !busy;
        github->Show(login);
        github->Enable(*kAccountOrigin && !clientId.empty());
        apple->Show(login && appleEnabled);
        purchase->Show(!session.empty() && !busy && !isPro && iapEnabled);
        refresh->Show(!session.empty() && !busy);
        logout->Show(!session.empty() && !busy);
        cancel->Show(busy && session.empty());
        code->Show(busy && !deviceCode.empty());
        Layout();
    }

    void Idle(const wxString& message) {
        timer.Stop();
        pending = {};
        success = {};
        deviceCode.clear();
        appleState.clear();
        code->Clear();
        ShowState(message);
    }

    void Request(std::string path, std::string body, std::function<void(const json&)> done,
                 bool authenticated = false) {
        // Only the future crosses threads. Closing the dialog discards late responses.
        std::packaged_task<Response()> task([path, body, token = authenticated ? session : ""] {
            return AccountRequest(path, body, token);
        });
        pending = task.get_future();
        success = std::move(done);
        std::thread(std::move(task)).detach();
        timer.Start(100);
    }

    void Tick() {
#ifdef OTERM_APPLE_IAP
        if (iapPending.valid()) {
            if (iapPending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            auto result = iapPending.get();
            iapPending = {};
            auto done = std::move(iapDone);
            iapDone = {};
            done(result);
            return;
        }
#endif
        if (!pending.valid()) return Poll();
        if (pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        timer.Stop();
        try {
            auto result = pending.get();
            if (result.status == 401 && !session.empty()) {
                session.clear();
                DeviceConfig::DeleteCredential(vaultKey);
                return Idle(tr("Session expired. Sign in again."));
            }
            if (result.status != 200) return Idle(tr("Account request failed. Please retry."));
            auto done = std::move(success);
            done(json::parse(result.body));
        } catch (const std::exception&) {
            Idle(tr("Invalid account response."));
        }
    }

    void StartGithub() {
        ShowState(tr("Connecting to GitHub..."), true);
        Request("/login/device/code", "client_id=" + clientId + "&scope=user%3Aemail",
            [this](const json& data) {
                deviceCode = data.at("device_code").get<std::string>();
                interval = data.value("interval", 5);
                deadline = Clock::now() + std::chrono::seconds(data.at("expires_in").get<int>());
                code->SetValue(wxString::FromUTF8(data.at("user_code").get<std::string>()));
                ShowState(tr("Enter this code at github.com/login/device"), true);
                code->SelectAll();
                wxLaunchDefaultBrowser("https://github.com/login/device");
                timer.StartOnce(interval * 1000);
            });
    }

    void StartAppleWeb() {
        ShowState(tr("Connecting to Apple..."), true);
        Request("/api/v1/auth/apple/start", "{}", [this](const json& data) {
            appleState = data.at("state").get<std::string>();
            deadline = Clock::now() + std::chrono::seconds(600);
            wxLaunchDefaultBrowser(wxString::FromUTF8(data.at("url").get<std::string>()));
            ShowState(tr("Complete sign-in in your browser."), true);
            timer.StartOnce(2000);
        });
    }

    void PollAppleWeb() {
        if (Clock::now() >= deadline) return Idle(tr("Apple sign-in expired."));
        Request("/api/v1/auth/apple/poll?state=" + appleState, "", [this](const json& data) {
            if (data.value("pending", false)) { timer.StartOnce(2000); return; }
            auto token = data.at("token").get<std::string>();
            if (token.size() != 64 || token.find_first_not_of("0123456789abcdef") != std::string::npos)
                return Idle(tr("Invalid account response."));
            session = token;
            Profile();
        });
    }

    void Poll() {
        if (!appleState.empty()) return PollAppleWeb();
        if (deviceCode.empty()) return;
        if (Clock::now() >= deadline) return Idle(tr("GitHub code expired."));
        Request("/login/oauth/access_token", "client_id=" + clientId + "&device_code=" + deviceCode +
                "&grant_type=urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Adevice_code",
            [this](const json& data) {
                auto error = data.value("error", "");
                if (error == "slow_down") interval += 5;
                if (error == "authorization_pending" || error == "slow_down")
                    timer.StartOnce(interval * 1000);
                else if (!error.empty()) Idle(tr("GitHub authorization denied or expired."));
                else Exchange("github", data.at("access_token").get<std::string>());
            });
    }

    void Exchange(const std::string& provider, const std::string& credential) {
        deviceCode.clear();
        ShowState(tr("Signing in..."), true);
        Request("/api/v1/auth/oauth", json{{"provider", provider}, {"credential", credential}}.dump(),
            [this](const json& data) {
                auto token = data.at("token").get<std::string>();
                if (token.size() != 64 || token.find_first_not_of("0123456789abcdef") != std::string::npos)
                    return Idle(tr("Invalid account response."));
                session = token;
                Profile();
            });
    }

    void Profile() {
        ShowState(tr("Loading account..."), true);
        Request("/api/v1/me", "", [this](const json& data) {
            // Providers may not return an email at all; fall back to the
            // stable account id ("github:12345", "apple:...").
            const auto& emailField = data.at("email");
            auto name = emailField.is_string()
                ? emailField.get<std::string>()
                : data.at("id").get<std::string>();
            auto email = wxString::FromUTF8(name);
            auto& license = License::Instance();
            isPro = data.at("pro").get<bool>();
            if (isPro) {
                auto key = data.at("key").get<std::string>();
                std::string error;
                if (key != license.Key()) {
                    // `id` is "provider:subject" — the account bound keys
                    // are signed against; `session` lets /activate enforce it.
                    if (!license.Set(key, data.at("id").get<std::string>(),
                                     session, error))
                        return Idle(tr("License activation failed."));
                    accountLid = license.GetInfo().lid;
                }
                email += "  /  Pro";
            } else {
                ClearAccountLicense();
                email += "  /  Free";
            }
#if defined(__APPLE__) || defined(_WIN32)
            auto stored = session + ":" + accountLid;
            if (DeviceConfig::LoadCredential(vaultKey) != stored &&
                !DeviceConfig::StoreCredential(vaultKey, stored))
                email += "\n" + tr("Session could not be saved.");
#endif
            Idle(email);
        }, true);
    }

    void ClearAccountLicense() {
        auto& license = License::Instance();
        if (!accountLid.empty() && accountLid == license.GetInfo().lid) license.Clear();
        accountLid.clear();
    }

    void Load() {
        loaded = true;
        if (session.empty()) {
            auto stored = DeviceConfig::LoadCredential(vaultKey);
            if (stored.find(':') == 64) {
                session = stored.substr(0, 64);
                accountLid = stored.substr(65);
            }
        }
        if (!session.empty()) Profile();
    }

    void Buy() {
#ifdef OTERM_APPLE_IAP
        ShowState(tr("Preparing purchase..."), true);
        Request("/api/v1/iap/account", "", [this](const json& data) {
            ShowState(tr("Complete the purchase in the App Store sheet."), true);
            iapPending = StartIapPurchase(OTERM_APPLE_PRODUCT_ID,
                                          data.at("account_token").get<std::string>());
            iapDone = [this](const IapResult& r) {
                if (r.status == IapResult::Ok) {
                    ShowState(tr("Verifying purchase..."), true);
                    Request("/api/v1/iap/verify",
                        json{{"signedTransaction", r.jws}}.dump(),
                        [this](const json&) { Profile(); }, true);
                } else if (r.status == IapResult::Cancelled) Idle(tr("Purchase cancelled."));
                else if (r.status == IapResult::Pending) Idle(tr("Purchase pending approval."));
                else if (r.status == IapResult::NoProduct) Idle(tr("Product unavailable."));
                else Idle(tr("Purchase failed. Please retry."));
            };
        }, true);
#else
        ShowState(tr("Preparing checkout..."), true);
        Request("/api/v1/iap/checkout", "{}", [this](const json& data) {
            wxLaunchDefaultBrowser(wxString::FromUTF8(data.at("checkout_url").get<std::string>()));
            Idle(tr("Complete the purchase in your browser, then click Refresh."));
        }, true);
#endif
    }

    void SignOut() {
        auto token = std::exchange(session, "");
        DeviceConfig::DeleteCredential(vaultKey);
        ClearAccountLicense();
        Idle(tr("Signed out"));
        std::thread([token] { AccountRequest("/api/v1/auth/logout", "{}", token); }).detach();
    }

public:
    explicit AccountPanel(wxWindow* parent) : wxPanel(parent) {
        auto layout = new wxBoxSizer(wxVERTICAL);
        status = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxSize(380, 54));
        layout->Add(status, 0, wxALL | wxALIGN_CENTER, 12);
        code = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxSize(240, -1),
                              wxTE_READONLY | wxTE_CENTER);
        layout->Add(code, 0, wxALIGN_CENTER | wxBOTTOM, 10);
        auto button = [&](const char* label, auto action) {
            auto b = new wxButton(this, wxID_ANY, tr(label), wxDefaultPosition, wxSize(240, -1));
            b->Bind(wxEVT_BUTTON, [action](wxCommandEvent&) { action(); });
            layout->Add(b, 0, wxALIGN_CENTER | wxBOTTOM, 8);
            return b;
        };
        github = button("Sign in with GitHub", [this] { StartGithub(); });
        apple = button("Sign in with Apple", [this] {
#ifdef __APPLE__
            ShowState(tr("Signing in..."), true);
            SignInWithApple(GetHandle(), [panel = wxWeakRef<AccountPanel>(this)](std::string token) {
                if (!panel) return;
                if (token.empty()) panel->Idle(tr("Apple sign-in cancelled or failed."));
                else panel->Exchange("apple", token);
            });
            cancel->Hide();
#else
            StartAppleWeb();
#endif
        });
#ifdef __APPLE__
        appleEnabled = *kAccountOrigin && CanSignInWithApple();
#else
        appleEnabled = *kAccountOrigin;
#endif
        purchase = button("Upgrade to Pro", [this] { Buy(); });
#ifdef OTERM_APPLE_IAP
        iapEnabled = *kAccountOrigin && *OTERM_APPLE_PRODUCT_ID;
#else
        iapEnabled = *kAccountOrigin;
#endif
        refresh = button("refresh", [this] { Profile(); });
        logout = button("Sign out", [this] { SignOut(); });
        cancel = button("cancel", [this] { Idle(tr("Signed out")); });
        SetSizer(layout);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Tick(); });
        Bind(wxEVT_SHOW, [this](wxShowEvent& e) {
            if (e.IsShown() && !loaded && *kAccountOrigin) Load();
            e.Skip();
        });
        ShowState(!*kAccountOrigin ? tr("Account service not configured.") :
                  clientId.empty() ? tr("GitHub sign-in not configured.") : tr("Sign in to OTerm"));
    }
};
}

wxPanel* CreateAccountPanel(wxWindow* parent) { return new AccountPanel(parent); }
