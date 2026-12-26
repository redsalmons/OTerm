#include "AccountPanel.h"
#include "AccountHttp.h"
#include "AccountCache.h"
#include "License.h"
#include "LicenseIssuer.h"
#include "SignInIcons.h"
#include "TranslationHelper.h"
#include "UpgradeView.h"
#include "sync/SyncEngine.h"
#include "sync/SyncState.h"
#ifdef OTERM_APPLE_IAP
#include "IapPurchase.h"
#include "AppleSignIn.h"
#endif
#include <nlohmann/json.hpp>
#include <wx/image.h>
#include <wx/mstream.h>
#include <wx/statline.h>
#include <wx/weakref.h>
#include <algorithm>
#include <chrono>
#include <ctime>
#include <future>
#include <thread>
#include <utility>
#include <vector>

#ifndef OTERM_APPLE_PRODUCT_ID
#define OTERM_APPLE_PRODUCT_ID ""
#endif

namespace {
using json = nlohmann::json;
using Clock = std::chrono::steady_clock;
using Response = SyncHttpClient::Response;
std::string session, accountLid;
wxString accountName;

wxString tr(const char* text) { return TranslationHelper::Tr(text); }

// Fetch the account's sync-space credentials and join it. Session auth
// only when the locally held key is bound to THIS account — a key bound
// to another account (or none) leaves the sandbox ticket to carry it.
void EnrollSyncCore(const std::string& session, const std::string& accountId) {
    const auto info = License::Instance().GetInfo();
    auto ticket = info.bound && info.account == accountId
        ? std::string{} : License::Instance().SandboxTicket();
    std::fprintf(stderr, "sync enroll: start account=%s bound=%d ticket=%d\n",
                 accountId.c_str(), info.bound, !ticket.empty());
    std::thread([session, ticket] {
        auto resp = AccountRequest("/api/v1/sync/enroll", "", session, ticket);
        if (resp.status != 200) {
            std::fprintf(stderr, "sync enroll: HTTP %d ticket=%d %s\n",
                         resp.status, !ticket.empty(), resp.body.c_str());
            return;
        }
        try {
            auto data = json::parse(resp.body);
            std::string err;
            if (!SyncEngine::Instance().EnrollAccount(kAccountOrigin,
                    data.value("ns", ""), data.value("secret", ""),
                    !ticket.empty(), err))
                std::fprintf(stderr, "sync enroll: %s\n", err.c_str());
        } catch (const std::exception&) {}
    }).detach();
}

wxBitmapBundle SignInBitmap(const oterm::SignInIconSet& icon) {
    static const bool pngReady = [] {
        if (!wxImage::FindHandler(wxBITMAP_TYPE_PNG))
            wxImage::AddHandler(new wxPNGHandler);
        return true;
    }();
    (void)pngReady;
    const bool darkUi = wxSystemSettings::GetAppearance().IsDark();
    const unsigned char *p16 = darkUi ? icon.dark16 : icon.light16,
                        *p32 = darkUi ? icon.dark32 : icon.light32;
    const unsigned n16 = darkUi ? icon.dark16n : icon.light16n,
                   n32 = darkUi ? icon.dark32n : icon.light32n;
    auto load = [](const unsigned char* p, unsigned n) {
        wxMemoryInputStream in(p, n);
        return wxBitmap(wxImage(in, wxBITMAP_TYPE_PNG));
    };
    // wxVector has no std::initializer_list ctor on wx 3.2 (distro builds);
    // a braced list there picks the iterator-pair ctor and fails to compile.
    wxVector<wxBitmap> bitmaps;
    bitmaps.push_back(load(p16, n16));
    bitmaps.push_back(load(p32, n32));
    return wxBitmapBundle::FromBitmaps(bitmaps);
}

class AccountPanel final : public wxPanel {
    using Entitlement = License::Entitlement;
    inline static std::vector<AccountPanel*> panels;
    wxTimer timer{this};
    wxTimer expiryTimer{this};
    wxTimer reconnect{this};
    bool refreshing = false;
    bool manualRefresh = false;
    wxBoxSizer* marketing = nullptr;
    UpgradeView* upgrade = nullptr;
    wxStaticText* activeTitle = nullptr;
    wxStaticText* status;
    wxButton *github, *google, *microsoft, *apple, *purchase, *refresh, *logout, *cancel;
    std::future<Response> pending;
    std::function<void(const json&)> success;
#ifdef OTERM_APPLE_IAP
    wxButton* restore;
    wxTimer priceTimer{this};
    std::future<IapResult> price;
    static void OnPurchase(Iap::State state) {
        if (session.empty()) return;
        if (state.refresh) {
            auto& license = License::Instance();
            if (license.GetAccess().type == Entitlement::Pro)
                accountLid = license.GetInfo().lid;
            UpdatePanels();
            if (accountName.empty() && !panels.empty()) panels.front()->Profile();
            return;
        }
        for (auto* panel : panels) {
            if (state.sessionExpired) panel->Profile();
            else {
                if (panel->refreshing) panel->StopRequest();
                panel->ShowState(tr(state.message), state.busy);
            }
        }
    }
#endif
    std::string webState;
    const char* webPollPath = "";
    Clock::time_point deadline;
    bool appleEnabled = false;
    bool iapEnabled = false;
    bool active = false;

    static void UpdatePanels(const wxString& notice = {}) {
        // Discard stale /me snapshots before displaying a new entitlement.
        for (auto* panel : panels) panel->Idle(notice);
    }

    wxString AccountSummary(const License::Access& access) {
        wxString summary = accountName;
        if (summary.empty() && !session.empty()) summary = tr("Signed in");
        if (access.type != Entitlement::Free && !summary.empty()) summary += "\n";
        if (access.type == Entitlement::SandboxPro) {
            const auto remaining = access.expiresAt - std::time(nullptr);
            expiryTimer.StartOnce(static_cast<int>(std::clamp<int64_t>(remaining, 1, 86400) * 1000));
            const wxDateTime expiry(static_cast<time_t>(access.expiresAt));
            summary += tr("Sandbox test license") + "\n" +
                       tr("Valid until:") + " " + expiry.Format("%Y-%m-%d %H:%M");
        } else if (access.type == Entitlement::Pro) {
            summary += tr("Perpetual license") + "\n" +
                       tr("Future Pro updates are included.");
        } else if (!accountName.empty()) {
            summary += "  /  " + tr("Free");
        }
        return summary;
    }

    void ShowState(const wxString& message, bool busy = false) {
        const auto access = License::Instance().GetAccess();
        const bool wasActive = active;
        active = access.type != Entitlement::Free;
        if (marketing) {
            marketing->ShowItems(!active);
            activeTitle->Show(active);
        }
        expiryTimer.Stop();
        wxString text = message;
        if (!busy && (active || !session.empty())) {
            text = AccountSummary(access);
            if (!message.empty()) {
                if (!text.empty()) text += "\n";
                text += message;
            }
        }
        const int width = marketing ? (active ? 360 : 600) : FromDIP(294);
        status->SetMinSize(wxSize(width, -1));
        status->SetLabelText(text);
        status->Wrap(width);
        bool login = session.empty() && !busy;
        github->Show(login);
        github->Enable(*kAccountOrigin);
        google->Show(login);
        google->Enable(*kAccountOrigin);
        microsoft->Show(login);
        microsoft->Enable(*kAccountOrigin);
        apple->Show(login && appleEnabled);
        bool offer = !session.empty() && !busy && !active && iapEnabled;
#ifdef OTERM_APPLE_IAP
        restore->Show(offer);
        offer = offer && !Iap::Current().awaitingDelivery;
#endif
        purchase->Show(offer);
        purchase->Enable(offer);
        refresh->Show(!session.empty() && !busy);
        refresh->Enable(!refreshing);
        refresh->SetLabelText(tr(manualRefresh ? "Refreshing..." : "refresh"));
        logout->Show(!session.empty() && !busy);
        cancel->Show(busy && session.empty());
        if (upgrade) upgrade->UpdateHeading(active, !session.empty(), busy);
        InvalidateBestSize();
        Layout();
        if (auto* dlg = wxDynamicCast(GetParent(), wxDialog)) {
            dlg->SetTitle(active ? wxString("OceanTerm Pro") : tr("upgradeToPro"));
            if (!dlg->GetSizer()) return; // The host fits the panel after construction.
            dlg->SetMinSize(wxDefaultSize);
            const wxSize need = dlg->GetSizer()->ComputeFittingWindowSize(dlg), cur = dlg->GetSize();
            dlg->SetMinSize(need);
            if (wasActive != active) {
                dlg->SetSize(need);
                dlg->CentreOnParent();
            } else if (need.x > cur.x || need.y > cur.y) {
                dlg->SetSize(std::max(need.x, cur.x), std::max(need.y, cur.y));
            }
            dlg->Layout();
        }
    }

    void StopRequest() {
        timer.Stop();
        reconnect.Stop();
        refreshing = manualRefresh = false;
        pending = {};
        success = {};
        webState.clear();
    }

    void Idle(const wxString& message) {
        StopRequest();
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
        if (!pending.valid()) return Poll();
        if (pending.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        timer.Stop();
        try {
            auto result = pending.get();
            if (result.status == 401 && !session.empty()) {
                return ResetSession(tr("Session expired. Sign in again."));
            }
            if (result.status != 200) {
                const bool retry = refreshing && (!result.status || result.status >= 500);
                if (refreshing) {
                    // A failed refresh must not display residual account
                    // data: the service never confirmed this session, so
                    // the cached name/lid are dropped and locally stored
                    // keys suppressed until verification succeeds.
                    accountName.clear();
                    accountLid.clear();
                    License::Instance().SetLocalSuppressed(true);
                }
                Idle(tr(AccountFailure(result)));
                if (retry) reconnect.StartOnce(60000);
                return;
            }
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
            SignedIn(token);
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
                SignedIn(token);
            });
    }


    void SignedIn(const std::string& token) {
        session = token;
        accountName.clear();
        accountLid.clear();
        License::Instance().SetLocalSuppressed(true);
        AccountCache{session, {}, {}}.Save();
        UpdatePanels();
#ifdef OTERM_APPLE_IAP
        Iap::SetSession(session);
#endif
        Profile();
    }

    void Profile(bool manual = false) {
        if (refreshing || session.empty()) return;
#ifdef OTERM_APPLE_IAP
        if (Iap::Current().busy) return ShowState(tr(Iap::Current().message), true);
#endif
        reconnect.Stop();
        refreshing = true;
        manualRefresh = manual;
        ShowState({});
        Request("/api/v1/me", "", [this](const json& data) {
            // Providers may not return an email at all; fall back to the
            // stable account id ("github:12345", "apple:...").
            const auto& emailField = data.at("email");
            auto name = emailField.is_string()
                ? emailField.get<std::string>()
                : data.at("id").get<std::string>();
            accountName = wxString::FromUTF8(name);
            auto& license = License::Instance();
            if (data.at("pro").get<bool>()) {
                auto key = data.at("key").get<std::string>();
                std::string error;
                if (key != license.Key()) {
                    // `id` is "provider:subject" — the account bound keys
                    // are signed against; `session` lets /activate enforce it.
                    if (!license.Set(key, data.at("id").get<std::string>(),
                                     session, error))
                        return Idle(tr("License activation failed."));
                }
                accountLid = license.GetInfo().lid;
            } else {
                ClearAccountLicense();
            }
            // A live sandbox grant reported by the server restores the test
            // ticket on sign-in; absence clears a stale one.
            const auto sb = data.find("sandbox");
            if (sb != data.end()) {
                const auto ticket = sb->is_object() ? sb->value("ticket", std::string{}) : std::string{};
                const auto expiry = sb->is_object() ? sb->value("expires_at", int64_t{0}) : int64_t{0};
                if (!license.SetSandbox(ticket, expiry))
                    return Idle(tr("License activation failed."));
            }
            // While signed in the service's word is final: only a delivered
            // license or live sandbox grant lifts suppression of locally
            // persisted keys (stale files, copied keys, offline caches).
            license.SetLocalSuppressed(!data.at("pro").get<bool>() &&
                                       license.SandboxTicket().empty());
            wxString notice;
            const auto saved = AccountCache::Load();
            if ((saved.token != session || saved.lid != accountLid || saved.name != name) &&
                !AccountCache{session, accountLid, name}.Save())
                notice = tr("Session could not be saved.");
#ifdef OTERM_APPLE_IAP
            Iap::SetSession(session);
#endif
            UpdatePanels(notice);
            // Pro accounts own a sync space: fetch its credentials once.
            if ((data.at("pro").get<bool>() || !License::Instance().SandboxTicket().empty()) &&
                !SyncState::Instance().Joined())
                EnrollSync(data.at("id").get<std::string>());
#ifdef OTERM_APPLE_IAP
            const auto state = Iap::Current();
            if (!state.sessionExpired && !state.refresh &&
                (state.busy || (state.awaitingDelivery && !active))) OnPurchase(state);
#endif
        }, true);
    }

    void EnrollSync(const std::string& accountId) {
        EnrollSyncCore(session, accountId);
    }

    void ClearAccountLicense() {
        auto& license = License::Instance();
        if (!accountLid.empty() && accountLid == license.GetInfo().lid) license.Clear();
        accountLid.clear();
    }

    void Load() {
        panels.push_back(this);
#ifdef OTERM_APPLE_IAP
        Iap::Observe(OnPurchase);
        price = Iap::Price();
        priceTimer.Start(200);
#endif
        if (session.empty()) {
            const auto stored = AccountCache::Load();
            // Only the token is trusted — it is the credential /me needs.
            // Cached name/lid are residual data: they display only after
            // the service confirms this session.
            session = stored.token;
        }
        if (!session.empty()) License::Instance().SetLocalSuppressed(true);
#ifdef OTERM_APPLE_IAP
        Iap::SetSession(session);
#endif
        if (!session.empty()) Profile();
        else ShowState({});
    }

    void Buy() {
        if (session.empty() || License::Instance().Pro()) return ShowState({});
        StopRequest();
#ifdef OTERM_APPLE_IAP
        Iap::Start(Iap::Action::Buy);
#else
        ShowState(tr("Preparing checkout..."), true);
        Request("/api/v1/iap/checkout", "{}", [this](const json& data) {
            wxLaunchDefaultBrowser(wxString::FromUTF8(data.at("checkout_url").get<std::string>()));
            Idle(tr("Complete the purchase in your browser, then click Refresh."));
        }, true);
#endif
    }

    void ResetSession(const wxString& message) {
        if (SyncState::Instance().Joined()) SyncEngine::Instance().LeaveSpace();
        session.clear();
        accountName.clear();
#ifdef OTERM_APPLE_IAP
        Iap::SetSession("");
#endif
        License::Instance().SetSandbox("", 0);
        License::Instance().SetLocalSuppressed(false);
        AccountCache::Clear();
        ClearAccountLicense();
        UpdatePanels(message);
    }

    void SignOut() {
        auto token = session;
        ResetSession(tr("Signed out"));
        std::thread([token] { AccountRequest("/api/v1/auth/logout", "{}", token); }).detach();
    }

    void AddSummary(wxBoxSizer* layout) {
        marketing = new wxBoxSizer(wxVERTICAL);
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
            tr("OceanTerm Pro · one-time purchase · bound to your account"),
            wxDefaultPosition, wxSize(600, -1), wxALIGN_CENTER_HORIZONTAL);
        title->SetFont(title->GetFont().Scaled(1.1).Bold());
        title->Wrap(600);
        layout->AddStretchSpacer(1);
        marketing->Add(title, 0, wxLEFT | wxRIGHT | wxTOP | wxALIGN_CENTER, 12);
        line("• Perpetual license — one-time purchase, lifetime use.", 6);
        line("• End-to-end encrypted (E2EE) cloud sync.");
        line("• Cross-platform: macOS, Windows, Linux — one license, all devices.");
        line("• Federated sign-in via GitHub or Apple — credentials never touch OceanTerm.", 4);
        line("• Account-bound license — activates on sign-in; not transferable.");
        line("• Refund = license revocation; Free tier stays functional.");
        line("• Future Pro updates included free for license holders.");
        marketing->Add(bullets, 0, wxTOP | wxALIGN_CENTER_HORIZONTAL, 4);
        layout->Add(marketing, 0, wxALIGN_CENTER);
        activeTitle = new wxStaticText(this, wxID_ANY, tr("OceanTerm Pro is active"));
        activeTitle->SetFont(activeTitle->GetFont().Scaled(1.2).Bold());
        layout->Add(activeTitle, 0, wxALIGN_CENTER | wxALL, 16);
        status = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition,
                                  wxSize(600, -1), wxALIGN_CENTER_HORIZONTAL);
        status->Wrap(600);
        status->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
        // Keep the status block a fixed two text lines below the bullets.
        marketing->Add(0, status->GetCharHeight() * 2, 0);
        layout->Add(status, 0, wxLEFT | wxRIGHT | wxALIGN_CENTER, 0);
        layout->AddStretchSpacer(1);
        auto sep = new wxStaticLine(this);
        layout->Add(sep, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);
    }

    void AddActions(wxWindow* host, wxBoxSizer* layout) {
        auto button = [&](const char* label, auto action,
                          const oterm::SignInIconSet* icon = nullptr) {
            auto* b = icon ? new SignInButton(host, tr(label), SignInBitmap(*icon))
                           : new wxButton(host, wxID_ANY, tr(label));
            if (upgrade) {
                if (!icon) b->SetMinSize(FromDIP(wxSize(240, 40)));
                layout->Add(b, 0, wxEXPAND | wxBOTTOM, FromDIP(10));
            } else {
                b->SetMinSize(wxSize(std::max(FromDIP(240), b->GetBestSize().x + FromDIP(16)), -1));
                layout->Add(b, 0, wxALIGN_CENTER | wxBOTTOM, 8);
            }
            b->Bind(wxEVT_BUTTON, [action](wxCommandEvent&) { action(); });
            return b;
        };
        github = button("Sign in with GitHub",
            [this] { StartWebLogin("/api/v1/auth/github/start", "/api/v1/auth/github/poll"); },
            &oterm::kIconGithub);
        google = button("Sign in with Google",
            [this] { StartWebLogin("/api/v1/auth/google/start", "/api/v1/auth/google/poll"); },
            &oterm::kIconGoogle);
        microsoft = button("Sign in with Microsoft",
            [this] { StartWebLogin("/api/v1/auth/microsoft/start", "/api/v1/auth/microsoft/poll"); },
            &oterm::kIconMicrosoft);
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
        }, &oterm::kIconApple);
        appleEnabled = *kAccountOrigin;
        purchase = button("Upgrade to Pro", [this] { Buy(); });
#ifdef OTERM_APPLE_IAP
        iapEnabled = *kAccountOrigin && sizeof(OTERM_APPLE_PRODUCT_ID) > 1;
        restore = button("Restore Purchases", [] { Iap::Start(Iap::Action::Restore); });
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (price.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
            priceTimer.Stop();
            auto value = price.get().jws;
            if (!value.empty()) {
                purchase->SetLabelText(tr("Upgrade to Pro") + " - " + wxString::FromUTF8(value));
                purchase->SetMinSize(wxSize(std::max(FromDIP(240), purchase->GetBestSize().x),
                                             upgrade ? FromDIP(40) : -1));
                purchase->GetParent()->Layout();
            }
        }, priceTimer.GetId());
#else
        iapEnabled = *kAccountOrigin;
#endif
        refresh = button("refresh", [this] {
#ifdef OTERM_APPLE_IAP
            if (Iap::Current().awaitingDelivery) Iap::Start(Iap::Action::Recover);
#endif
            Profile(true);
        });
        logout = button("Sign out", [this] { SignOut(); });
        cancel = button("cancel", [this] { Idle(tr("Signed out")); });
    }

public:
    ~AccountPanel() override {
        panels.erase(std::remove(panels.begin(), panels.end(), this), panels.end());
    }

    explicit AccountPanel(wxWindow* parent) : wxPanel(parent) {
        auto layout = new wxBoxSizer(wxVERTICAL);
        if (wxDynamicCast(parent, wxDialog)) {
            upgrade = new UpgradeView(this);
            layout->Add(upgrade, 1, wxEXPAND);
            status = upgrade->Status();
            AddActions(upgrade, upgrade->Actions());
        } else {
            AddSummary(layout);
            AddActions(this, layout);
        }
        SetSizer(layout);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (IsShownOnScreen() && !pending.valid()) Profile();
        }, reconnect.GetId());
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            if (!session.empty()) ShowState({});
        }, expiryTimer.GetId());
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) { Tick(); }, timer.GetId());
        // ShowModal() can show the parent without sending wxEVT_SHOW to its children.
        if (*kAccountOrigin) Load();
        else ShowState(tr("Account service not configured."));
    }
};
}

wxPanel* CreateAccountPanel(wxWindow* parent) { return new AccountPanel(parent); }

// Headless sign-in restore for launch: validate the cached session, restore
// license/sandbox state, then enroll into the account's sync space. Panels
// still run their own Profile() for display when they open.
void RestoreAccountSession() {
    const auto stored = AccountCache::Load();
    if (stored.token.empty()) return;
    session = stored.token;
    // Until the service confirms this session, locally persisted keys and
    // tickets must not surface as Pro — residual data is not an entitlement.
    License::Instance().SetLocalSuppressed(true);
#ifdef OTERM_APPLE_IAP
    Iap::SetSession(session);
#endif
    const auto token = session;
    std::thread([token] {
        auto resp = AccountRequest("/api/v1/me", "", token, "");
        if (resp.status != 200) return;
        try {
            auto data = json::parse(resp.body);
            auto& license = License::Instance();
            if (data.at("pro").get<bool>()) {
                const auto key = data.at("key").get<std::string>();
                std::string error;
                if (key != license.Key())
                    license.Set(key, data.at("id").get<std::string>(), token, error);
            }
            const auto sb = data.find("sandbox");
            if (sb != data.end() && sb->is_object())
                license.SetSandbox(sb->value("ticket", std::string{}),
                                   sb->value("expires_at", int64_t{0}));
            license.SetLocalSuppressed(!data.at("pro").get<bool>() &&
                                       license.SandboxTicket().empty());
            if ((data.at("pro").get<bool>() || !license.SandboxTicket().empty()) &&
                !SyncState::Instance().Joined())
                EnrollSyncCore(token, data.at("id").get<std::string>());
        } catch (const std::exception&) {}
    }).detach();
}
