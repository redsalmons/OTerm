// Exercise both live wx panels without StoreKit, network or Keychain access.
#include "AccountPanel.h"
#include "AccountCache.h"
#include "AccountHttp.h"
#include "AppleSignIn.h"
#include "DeviceConfig.h"
#include "IapPurchase.h"
#include "License.h"
#include "TranslationHelper.h"
#include <wx/notebook.h>
#include <atomic>
#include <cassert>
#include <ctime>

static std::atomic<int> requests{0};
static License::Access rights{License::Entitlement::Pro};
static std::string cached = std::string(64, 'a') + ":local";
static std::atomic<bool> offline{true};
static std::function<void(Iap::State)> notify;
wxString TranslationHelper::Translate(const wxString& text) { return text; }
bool CanSignInWithApple() { return false; }
void SignInWithApple(void*, std::function<void(std::string)>) { std::abort(); }
std::string DeviceConfig::LoadCredential(const std::string&) { return cached; }
bool DeviceConfig::StoreCredential(const std::string&, const std::string& value) {
    cached = value;
    return true;
}
void DeviceConfig::DeleteCredential(const std::string&) { cached.clear(); }
License::License() = default;
License& License::Instance() { static License license; return license; }
License::Info License::GetInfo() const { return {true, true, "local"}; }
License::Access License::GetAccess() const { return rights; }
bool License::Pro() const { return rights.type != Entitlement::Free; }
std::string License::Key() const { return {}; }
void License::Clear() { rights = {Entitlement::Free}; }
bool License::Set(const std::string&, const std::string&, const std::string&, std::string&) { return false; }
void Iap::Observe(std::function<void(State)> fn) { notify = fn; }
Iap::State Iap::Current() { return {}; }
void Iap::SetSession(const std::string&) {}
void Iap::Start(Action) { std::abort(); }
std::future<IapResult> Iap::Price() {
    std::promise<IapResult> p;
    p.set_value({});
    return p.get_future();
}
SyncHttpClient::Response AccountRequest(const std::string& path, const std::string&, const std::string&) {
    if (path == "/api/v1/auth/logout") return {200, "{}"};
    assert(path == "/api/v1/me");
    ++requests;
    if (offline) return {0, {}, "timeout"};
    return {200, R"({"email":"test@example.org","pro":false})"};
}

static wxWindow* visible(wxWindow* panel, const wxString& label) {
    for (auto child : panel->GetChildren()) {
        if (!child->IsShown()) continue;
        if (child->GetLabel().Contains(label)) return child;
        if (auto match = visible(child, label)) return match;
    }
    return nullptr;
}

static void click(wxPanel* panel, const wxString& label) {
    auto child = visible(panel, label);
    assert(child && child->GetLabel() == label && child->IsEnabled());
    wxCommandEvent event(wxEVT_BUTTON, child->GetId());
    child->GetEventHandler()->ProcessEvent(event);
}

class Probe final : public wxApp {
    wxTimer check;
    wxDialog* dialog;
    wxPanel *first, *second;
    int count = 0;
public:
    bool OnInit() override {
        assert(AccountCache::Load().lid == "local" && AccountCache::Load().name.empty());
        cached += ":github:example";
        dialog = new wxDialog(nullptr, wxID_ANY, "upgradeToPro");
        first = CreateAccountPanel(dialog);
        auto layout = new wxBoxSizer(wxVERTICAL);
        layout->Add(first, 1, wxEXPAND);
        dialog->SetSizerAndFit(layout);
        auto host = new wxFrame(nullptr, wxID_ANY, "Settings");
        auto pages = new wxNotebook(host, wxID_ANY);
        pages->AddPage(new wxPanel(pages), "General");
        check.SetOwner(this);
        Bind(wxEVT_TIMER, [this, pages](wxTimerEvent&) {
            assert(dialog->IsModal());
            if (offline) {
                // A modal child need not receive wxEVT_SHOW. No other panel has registered yet.
                assert(notify && requests == 1);
                assert(visible(first, "github:example") && dialog->GetTitle() == "OceanTerm Pro");
                assert(visible(first, "timed out") && visible(first, "Perpetual license"));
                offline = false;
                click(first, "refresh");
                assert(visible(first, "Refreshing...") && visible(first, "Sign out"));
                second = CreateAccountPanel(pages);
                pages->AddPage(second, "Account");
                check.StartOnce(600);
                return;
            }
            assert(AccountCache::Load().name == "test@example.org");
            assert(visible(first, "Free") && visible(second, "Free"));
            count = requests;
            const auto size = dialog->GetSize();
            rights = {License::Entitlement::SandboxPro, std::time(nullptr) + 3600};
            notify({"", false, true});
            pages->SetSelection(1);
            for (auto panel : {first, second}) {
                assert(visible(panel, "Sandbox test license") && visible(panel, "Valid until:"));
                assert(!visible(panel, "Upgrade to Pro") && !visible(panel, "Restore Purchases"));
                assert(!visible(panel, "one-time purchase"));
            }
            assert(dialog->GetTitle() == "OceanTerm Pro" && dialog->GetSize() == size);
            rights = {License::Entitlement::Pro};
            notify({"", false, true});
            assert(visible(first, "Perpetual license") && visible(second, "Future Pro updates"));
            rights = {License::Entitlement::Free};
            notify({"", false, true});
            assert(visible(first, "Upgrade to Pro") && visible(second, "Restore Purchases"));
            assert(dialog->GetTitle() == "upgradeToPro");
            click(second, "Sign out");
            assert(cached.empty() && !visible(first, "test@example.org") && visible(first, "Sign in with GitHub"));
            assert(visible(first, "Privacy policy") && !visible(second, "Privacy policy"));
            int bottom = 0;
            for (const char* name : {"GitHub", "Google", "Microsoft", "Apple"}) {
                auto button = visible(first, wxString("Sign in with ") + name);
                assert(button && button->GetRect().GetLeft() >= first->GetSize().x * 4 / 9);
                assert(button->GetRect().GetRight() < first->GetSize().x);
                assert(button->GetPosition().y > bottom);
                bottom = button->GetRect().GetBottom();
                assert(bottom < first->GetSize().y);
            }
            dialog->EndModal(wxID_OK);
        }, check.GetId());
        CallAfter([this, host] {
            check.StartOnce(600);
            dialog->ShowModal();
            dialog->Destroy();
            host->Destroy();
        });
        return true;
    }
    int OnExit() override { return count > 0 && requests == count ? 0 : 1; }
};
wxIMPLEMENT_APP(Probe);
