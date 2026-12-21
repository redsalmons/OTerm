#include "AccountPanel.h"
#include "AccountHttp.h"
#include "DeviceConfig.h"
#include "License.h"
#include "LicenseIssuer.h"
#include "TranslationHelper.h"
#ifdef OTERM_APPLE_IAP
#include "IapPurchase.h"
#include "AppleSignIn.h"
#endif
#include <nlohmann/json.hpp>
#include <wx/statline.h>
#include <wx/weakref.h>
#include <algorithm>
#include <chrono>
#include <future>
#include <thread>
#include <utility>

#ifndef OTERM_APPLE_PRODUCT_ID
#define OTERM_APPLE_PRODUCT_ID ""
#endif

namespace {
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using Response = SyncHttpClient::Response;
const std::string vaultKey = std::string("account:") + kAccountOrigin;
std::string session, accountLid;

wxString tr(const char* text) { return TranslationHelper::Tr(text); }

class AccountPanel final : public wxPanel {
    wxTimer timer{this};
    wxStaticText* status;
    wxButton *github, *apple, *purchase, *refresh, *logout, *cancel;
    std::future<Response> pending;
    std::function<void(const json&)> success;
#ifdef OTERM_APPLE_IAP
    std::future<IapResult> iapPending;
    std::function<void(const IapResult&)> iapDone;
#endif
    std::string webState;
    const char* webPollPath = "";
    Clock::time_point deadline;
    bool appleEnabled = false;
    bool iapEnabled = false;
    bool isPro = false;
    bool loaded = false;

    void ShowState(const wxString& message, bool busy = false) {
        status->SetLabelText(message);
        status->Wrap(600);
        bool login = session.empty() && !busy;
        github->Show(login);
        github->Enable(*kAccountOrigin);
        apple->Show(login && appleEnabled);
        purchase->Show(!session.empty() && !busy && !isPro && iapEnabled);
        refresh->Show(!session.empty() && !busy);
        logout->Show(!session.empty() && !busy);
        cancel->Show(busy && session.empty());
        Layout();
        // Content height changes with state; grow the hosting dialog
        // if needed, never shrink a size the user chose.
        if (auto* dlg = wxDynamicCast(GetParent(), wxDialog)) {
            const wxSize need = dlg->GetBestSize(), cur = dlg->GetSize();
            if (need.x > cur.x || need.y > cur.y) {
                dlg->SetSize(std::max(need.x, cur.x), std::max(need.y, cur.y));
                dlg->SetMinSize(dlg->GetSize());
            }
        }
    }

    void Idle(const wxString& message) {
        timer.Stop();
        pending = {};
        success = {};
        webState.clear();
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

    // Web OAuth — same UX for GitHub and Apple: open the provider's
    // authorize URL in the browser, the server callback provisions the
    // session, and we poll it out.
    void StartWebLogin(const char* startPath, const char* pollPath) {
        ShowState(tr("Connecting..."), true);
        Request(startPath, "{}", [this, pollPath](const json& data) {
            webState = data.at("state").get<std::string>();
            webPollPath = pollPath;
            deadline = Clock::now() + std::chrono::seconds(600);
            wxLaunchDefaultBrowser(wxString::FromUTF8(data.at("url").get<std::string>()));
            ShowState(tr("Complete sign-in in your browser."), true);
            timer.StartOnce(2000);
        });
    }

    void PollWeb() {
        if (Clock::now() >= deadline) return Idle(tr("Sign-in expired."));
        Request(std::string(webPollPath) + "?state=" + webState, "", [this](const json& data) {
            if (data.value("pending", false)) { timer.StartOnce(2000); return; }
            auto token = data.at("token").get<std::string>();
            if (token.size() != 64 || token.find_first_not_of("0123456789abcdef") != std::string::npos)
                return Idle(tr("Invalid account response."));
            session = token;
            Profile();
        });
    }

    void Poll() {
        if (!webState.empty()) return PollWeb();
    }

    void Exchange(const std::string& provider, const std::string& credential) {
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
                email += "\n" + tr("OTerm Pro is active on this account.");
            } else {
                ClearAccountLicense();
                email += "  /  " + tr("Free");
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
        // One label per line keeps each msgid a single line of text.
        // Bullets live in their own sizer: the block is centered while
        // each line stays left-aligned.
        auto bullets = new wxBoxSizer(wxVERTICAL);
        auto line = [this, bullets](const char* text, int top = 0) {
            auto t = new wxStaticText(this, wxID_ANY, tr(text),
                                      wxDefaultPosition, wxSize(600, -1));
            t->Wrap(600);
            bullets->Add(t, 0, wxTOP | wxALIGN_LEFT, top);
        };
        auto title = new wxStaticText(this, wxID_ANY,
            tr("OTerm Pro · one-time purchase · bound to your account"),
            wxDefaultPosition, wxSize(600, -1), wxALIGN_CENTER_HORIZONTAL);
        title->SetFont(title->GetFont().Scaled(1.1).Bold());
        title->Wrap(600);
        layout->AddStretchSpacer(1);
        layout->Add(title, 0, wxLEFT | wxRIGHT | wxTOP | wxALIGN_CENTER, 12);
        line("• Pro includes everything in Free.", 6);
        line("• End-to-end encrypted cloud sync.");
        line("• Works on every device you sign in: macOS, Windows, Linux");
        line("• Sign in via GitHub or Apple — OTerm never sees your credentials.", 4);
        line("• Do not share your account — its data syncs across devices.");
        line("• The license follows your account — Pro activates on sign-in.");
        line("• Refunds revoke the license — Free keeps working.");
        line("• New Pro features stay free for existing Pro users.");
        layout->Add(bullets, 0, wxTOP | wxALIGN_CENTER_HORIZONTAL, 4);
        status = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition,
                                  wxSize(600, -1), wxALIGN_CENTER_HORIZONTAL);
        status->Wrap(600);
        status->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
        // Keep the status block a fixed two text lines below the bullets.
        layout->Add(0, status->GetCharHeight() * 2, 0);
        layout->Add(status, 0, wxLEFT | wxRIGHT | wxALIGN_CENTER, 0);
        layout->AddStretchSpacer(1);
        auto sep = new wxStaticLine(this);
        layout->Add(sep, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);
        auto button = [&](const char* label, auto action) {
            auto b = new wxButton(this, wxID_ANY, tr(label), wxDefaultPosition, wxSize(240, -1));
            b->Bind(wxEVT_BUTTON, [action](wxCommandEvent&) { action(); });
            layout->Add(b, 0, wxALIGN_CENTER | wxBOTTOM, 8);
            return b;
        };
        github = button("Sign in with GitHub",
            [this] { StartWebLogin("/api/v1/auth/github/start", "/api/v1/auth/github/poll"); });
        apple = button("Sign in with Apple", [this] {
#ifdef OTERM_APPLE_IAP
            // App Store guideline 4.8: the MAS build must offer native
            // Sign in with Apple. It needs the applesignin entitlement
            // backed by a provisioning profile; anything else (sandbox
            // test builds, DMG) uses the external web flow like every
            // other platform.
            if (!CanSignInWithApple())
                return StartWebLogin("/api/v1/auth/apple/start", "/api/v1/auth/apple/poll");
            ShowState(tr("Signing in..."), true);
            SignInWithApple(GetHandle(), [panel = wxWeakRef<AccountPanel>(this)](std::string token) {
                if (!panel) return;
                if (token.empty()) panel->Idle(tr("Apple sign-in cancelled or failed."));
                else panel->Exchange("apple", token);
            });
            cancel->Hide();
#else
            StartWebLogin("/api/v1/auth/apple/start", "/api/v1/auth/apple/poll");
#endif
        });
        appleEnabled = *kAccountOrigin;
        purchase = button("Upgrade to Pro", [this] { Buy(); });
        purchase->SetDefault();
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
        ShowState(*kAccountOrigin ? wxString() : tr("Account service not configured."));
    }
};
}

wxPanel* CreateAccountPanel(wxWindow* parent) { return new AccountPanel(parent); }
