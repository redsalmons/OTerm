#include "SettingsDialog.h"
#include "AccountPanel.h"
#include "MonospaceFontDialog.h"
#include "TranslationHelper.h"
#include "GlobalConfig.h"
#include "TerminalTheme.h"
#include "sync/SyncEngine.h"
#include "sync/SyncState.h"
#include "CryptoUtils.h"
#include "License.h"
#include "LicenseIssuer.h"
#include <wx/busyinfo.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/statbox.h>
#include <wx/notebook.h>

wxBEGIN_EVENT_TABLE(SettingsDialog, wxDialog)
    EVT_BUTTON(wxID_OK, SettingsDialog::OnOK)
    EVT_BUTTON(wxID_CANCEL, SettingsDialog::OnCancel)
wxEND_EVENT_TABLE()

SettingsDialog::SettingsDialog(wxWindow* parent)
    : wxDialog(parent, wxID_ANY, TranslationHelper::Tr("settings"), wxDefaultPosition, wxSize(520, 430)) {

    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);

    // Create Tab control (Notebook)
    wxNotebook* notebook = new wxNotebook(this, wxID_ANY);

    // -------------------------------------------------------------
    // Tab 1: Basic configuration
    // -------------------------------------------------------------
    wxPanel* basicPanel = new wxPanel(notebook, wxID_ANY);
    wxBoxSizer* basicSizer = new wxBoxSizer(wxVERTICAL);

    // Language selection
    wxBoxSizer* languageSizer = new wxBoxSizer(wxHORIZONTAL);
    languageSizer->Add(new wxStaticText(basicPanel, wxID_ANY, TranslationHelper::Tr("language")), 0, wxALIGN_CENTER_VERTICAL | wxALL, 5);

    wxArrayString languageChoices;
    languageChoices.Add(TranslationHelper::Tr("followSystem"));
    const auto& languages = TranslationHelper::Languages();
    for (const auto& language : languages) {
        languageChoices.Add(wxString::FromUTF8(language.nativeName));
    }
    m_languageChoice = new wxChoice(basicPanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, languageChoices);

    // Set current language
    std::string currentLang = GlobalConfig::GetLanguage();
    m_languageChoice->SetSelection(0);
    for (size_t i = 0; i < languages.size(); ++i) {
        if (currentLang == languages[i].code) m_languageChoice->SetSelection(static_cast<int>(i) + 1);
    }

    languageSizer->Add(m_languageChoice, 1, wxEXPAND | wxALL, 5);
    basicSizer->Add(languageSizer, 0, wxEXPAND | wxALL, 10);
    basicSizer->Add(new wxStaticText(basicPanel, wxID_ANY, TranslationHelper::Tr("languageRestartHint")),
                   0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 15);

    // Font selection
    wxBoxSizer* fontSizer = new wxBoxSizer(wxHORIZONTAL);
    fontSizer->Add(new wxStaticText(basicPanel, wxID_ANY, TranslationHelper::Tr("font")), 0, wxALIGN_CENTER_VERTICAL | wxALL, 5);

    std::string currentFontName = GlobalConfig::GetFontName();
    int currentFontSize = GlobalConfig::GetFontSize();

    m_fontButton = new wxButton(basicPanel, wxID_ANY, TranslationHelper::Tr("selectFont"));
    fontSizer->Add(m_fontButton, 0, wxALL, 5);

    m_fontDisplayText = new wxStaticText(basicPanel, wxID_ANY, wxString::FromUTF8(currentFontName.c_str()));
    fontSizer->Add(m_fontDisplayText, 1, wxEXPAND | wxALL, 5);
    basicSizer->Add(fontSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    // Bind font button event
    m_fontButton->Bind(wxEVT_BUTTON, &SettingsDialog::OnFontButtonClicked, this);

    // Font size
    wxBoxSizer* fontSizeSizer = new wxBoxSizer(wxHORIZONTAL);
    fontSizeSizer->Add(new wxStaticText(basicPanel, wxID_ANY, TranslationHelper::Tr("fontSize")), 0, wxALIGN_CENTER_VERTICAL | wxALL, 5);

    m_fontSizeSpin = new wxSpinCtrl(basicPanel, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS, 8, 72, currentFontSize);
    fontSizeSizer->Add(m_fontSizeSpin, 0, wxALL, 5);
    basicSizer->Add(fontSizeSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    basicPanel->SetSizer(basicSizer);
    notebook->AddPage(basicPanel, TranslationHelper::Tr("basicConfig"));

    // -------------------------------------------------------------
    // Tab 2: Theme
    // -------------------------------------------------------------
    wxPanel* themePanel = new wxPanel(notebook, wxID_ANY);
    wxBoxSizer* themeSizer = new wxBoxSizer(wxVERTICAL);

    const auto& themes = GetTerminalThemes();
    wxArrayString themeNames;
    int currentThemeIndex = 0;
    const std::string currentThemeId = GlobalConfig::GetThemeName();
    for (size_t i = 0; i < themes.size(); ++i) {
        themeNames.Add(TranslationHelper::Tr(themes[i].nameKey));
        if (themes[i].id == currentThemeId) currentThemeIndex = (int)i;
    }

    wxBoxSizer* themeChoiceSizer = new wxBoxSizer(wxHORIZONTAL);
    themeChoiceSizer->Add(new wxStaticText(themePanel, wxID_ANY, TranslationHelper::Tr("theme")), 0, wxALIGN_CENTER_VERTICAL | wxALL, 5);
    m_themeChoice = new wxChoice(themePanel, wxID_ANY, wxDefaultPosition, wxDefaultSize, themeNames);
    m_themeChoice->SetSelection(currentThemeIndex);
    themeChoiceSizer->Add(m_themeChoice, 1, wxEXPAND | wxALL, 5);
    themeSizer->Add(themeChoiceSizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    m_themePreview = new wxStaticText(themePanel, wxID_ANY,
        wxString::FromUTF8("Hello, world! 你好，世界 ABCabc 0123456789"));
    themeSizer->Add(m_themePreview, 0, wxEXPAND | wxALL, 10);

    m_themeChoice->Bind(wxEVT_CHOICE, &SettingsDialog::OnThemeChanged, this);
    UpdateThemePreview();

    themePanel->SetSizer(themeSizer);
    notebook->AddPage(themePanel, TranslationHelper::Tr("theme"));

    // -------------------------------------------------------------
    // Tab 3: Sync
    // -------------------------------------------------------------
    notebook->AddPage(CreateSyncPanel(notebook), TranslationHelper::Tr("sync"));
    notebook->AddPage(CreateAccountPanel(notebook), TranslationHelper::Tr("Account"));

    // Add notebook to dialog sizer
    mainSizer->Add(notebook, 1, wxEXPAND | wxALL, 10);

    // Bottom standard buttons
    wxBoxSizer* bottomButtonSizer = new wxBoxSizer(wxHORIZONTAL);
    bottomButtonSizer->Add(new wxButton(this, wxID_OK, TranslationHelper::Tr("save")), 0, wxALL, 5);
    bottomButtonSizer->Add(new wxButton(this, wxID_CANCEL, TranslationHelper::Tr("cancel")), 0, wxALL, 5);
    mainSizer->Add(bottomButtonSizer, 0, wxALIGN_RIGHT | wxLEFT | wxRIGHT | wxBOTTOM, 10);

    SetSizerAndFit(mainSizer);
    Centre();
}

SettingsDialog::~SettingsDialog() {
}

void SettingsDialog::OnOK(wxCommandEvent& event) {
    int selection = m_languageChoice->GetSelection();
    std::string newLang = selection == 0 ? "system" : TranslationHelper::Languages()[selection - 1].code;

    // Save language to config
    GlobalConfig::SetLanguage(newLang);

    // Save font settings
    GlobalConfig::SetFontName(m_fontDisplayText->GetLabel().ToStdString(wxConvUTF8));
    GlobalConfig::SetFontSize(m_fontSizeSpin->GetValue());

    // Save theme
    const int themeIndex = m_themeChoice->GetSelection();
    const auto& themes = GetTerminalThemes();
    if (themeIndex >= 0 && themeIndex < (int)themes.size()) {
        GlobalConfig::SetThemeName(themes[themeIndex].id);
    }

    GlobalConfig::SaveSettings();

    // Reload translations
    TranslationHelper::Load(wxString::FromUTF8(newLang.c_str()));

    EndModal(wxID_OK);
}

void SettingsDialog::OnCancel(wxCommandEvent& event) {
    EndModal(wxID_CANCEL);
}

void SettingsDialog::OnFontButtonClicked(wxCommandEvent& event) {
    std::string currentFontName = GlobalConfig::GetFontName();
    MonospaceFontDialog fontDialog(this, wxString::FromUTF8(currentFontName.c_str()));

    if (fontDialog.ShowModal() == wxID_OK) {
        wxString selectedFont = fontDialog.GetSelectedFont();
        if (!selectedFont.IsEmpty()) {
            m_fontDisplayText->SetLabel(selectedFont);
        }
    }
}

void SettingsDialog::OnThemeChanged(wxCommandEvent& event) {
    UpdateThemePreview();
}

void SettingsDialog::UpdateThemePreview() {
    const int index = m_themeChoice->GetSelection();
    const auto& themes = GetTerminalThemes();
    if (index < 0 || index >= (int)themes.size()) return;

    const TerminalTheme& theme = themes[index];
    m_themePreview->SetBackgroundColour(wxColour((theme.bg >> 16) & 0xFF,
                                                 (theme.bg >> 8) & 0xFF,
                                                 theme.bg & 0xFF));
    m_themePreview->SetForegroundColour(wxColour((theme.fg >> 16) & 0xFF,
                                                 (theme.fg >> 8) & 0xFF,
                                                 theme.fg & 0xFF));
    m_themePreview->Refresh();
}

// -------------------------------------------------------------
// Sync tab
// -------------------------------------------------------------

wxPanel* SettingsDialog::CreateSyncPanel(wxWindow* parent) {
    auto& st = SyncState::Instance();
    st.Load();

    m_syncPanel = new wxPanel(parent, wxID_ANY);
    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);

    m_syncStatusText = new wxStaticText(m_syncPanel, wxID_ANY, "");
    sizer->Add(m_syncStatusText, 0, wxEXPAND | wxALL, 10);

    wxBoxSizer* optSizer = new wxBoxSizer(wxHORIZONTAL);
    m_syncEnableCheck = new wxCheckBox(m_syncPanel, wxID_ANY,
                                     TranslationHelper::Tr("syncEnable"));
    m_syncEnableCheck->SetValue(st.Enabled());
    m_syncEnableCheck->Bind(wxEVT_CHECKBOX, [this](wxCommandEvent&) {
        auto& st = SyncState::Instance();
        st.SetEnabled(m_syncEnableCheck->GetValue());
        st.Save();
        if (st.Enabled()) SyncEngine::Instance().RequestSync();
        UpdateSyncPanel();
    });
    optSizer->Add(m_syncEnableCheck, 0, wxALIGN_CENTER_VERTICAL | wxALL, 5);
    sizer->Add(optSizer, 0, wxEXPAND | wxLEFT | wxRIGHT, 5);

    // Account enrollment is the only way in — pairing codes are gone.
    m_syncJoinHint = new wxStaticText(m_syncPanel, wxID_ANY,
                                      TranslationHelper::Tr("syncJoinHint"));
    m_syncJoinHint->Wrap(360);
    sizer->Add(m_syncJoinHint, 0, wxEXPAND | wxALL, 10);

    // Member section — visible only inside a space
    m_syncMemberSizer = new wxBoxSizer(wxVERTICAL);
    m_syncMembersText = new wxTextCtrl(m_syncPanel, wxID_ANY, "",
        wxDefaultPosition, wxSize(-1, 110),
        wxTE_MULTILINE | wxTE_READONLY);
    m_syncMemberSizer->Add(m_syncMembersText, 1, wxEXPAND | wxALL, 5);

    m_syncApproveSizer = new wxBoxSizer(wxVERTICAL);
    m_syncMemberSizer->Add(m_syncApproveSizer, 0, wxEXPAND);

    wxBoxSizer* btnSizer = new wxBoxSizer(wxHORIZONTAL);

    wxButton* syncNowBtn = new wxButton(m_syncPanel, wxID_ANY,
                                        TranslationHelper::Tr("syncNow"));
    syncNowBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        SyncEngine::Instance().RequestSync();
        UpdateSyncPanel();
    });
    btnSizer->Add(syncNowBtn, 0, wxALL, 5);

    wxButton* leaveBtn = new wxButton(m_syncPanel, wxID_ANY,
                                      TranslationHelper::Tr("syncLeave"));
    leaveBtn->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (wxMessageBox(TranslationHelper::Tr("syncLeaveConfirm"),
                         TranslationHelper::Tr("syncLeave"),
                         wxYES_NO | wxICON_QUESTION, this) == wxYES) {
            SyncEngine::Instance().LeaveSpace();
            UpdateSyncPanel();
        }
    });
    btnSizer->Add(leaveBtn, 0, wxALL, 5);
    m_syncMemberSizer->Add(btnSizer, 0, wxALIGN_RIGHT);
    sizer->Add(m_syncMemberSizer, 1, wxEXPAND | wxALL, 5);

    m_syncPanel->SetSizer(sizer);
    UpdateSyncPanel();
    return m_syncPanel;
}

void SettingsDialog::UpdateSyncPanel() {
    if (!m_syncPanel) return;
    auto& st = SyncState::Instance();
    auto& eng = SyncEngine::Instance();
    const bool joined = st.Joined();

    wxString status;
    if (!joined) {
        status = TranslationHelper::Tr("syncNotJoined");
    } else {
        long t = eng.LastSyncAt() ? eng.LastSyncAt() : st.LastSyncAt();
        wxString when = t ? wxDateTime((time_t)t).Format("%H:%M")
                          : wxString("—");
        status = wxString::Format(TranslationHelper::Tr("syncStatusJoined"),
                                  (int)eng.MembersSnapshot().size(), when);
        std::string err = eng.LastError();
        if (!err.empty()) status += "  ·  " + wxString::FromUTF8(err.c_str());
    }
    m_syncStatusText->SetLabel(status);

    m_syncEnableCheck->Enable(joined);
    m_syncJoinHint->Show(!joined);
    m_syncMemberSizer->ShowItems(joined);

    if (joined) {
        wxString lines;
        const std::string selfPub = st.PublicB64();
        for (const auto& m : eng.MembersSnapshot()) {
            std::string fp = CryptoUtils::PubkeyFingerprint(
                CryptoUtils::Base64Decode(m.pubkey));
            wxString name = m.name.empty()
                ? wxString::FromUTF8(fp.c_str())
                : wxString::FromUTF8(m.name.c_str());
            lines += name + "  [" + wxString::FromUTF8(fp.substr(0, 8)) + "]";
            if (m.pubkey == selfPub)
                lines += " (" + TranslationHelper::Tr("syncThisDevice") + ")";
            lines += "\n";
        }
        m_syncMembersText->SetValue(lines);

        // Pending members need a manual approve — that click is the gate
        // keeping injected (e.g. stolen-account) devices out.
        m_syncApproveSizer->Clear(true);
        for (const auto& m : eng.PendingSnapshot()) {
            const std::string fp = CryptoUtils::PubkeyFingerprint(
                CryptoUtils::Base64Decode(m.pubkey));
            wxString name = m.name.empty()
                ? wxString::FromUTF8(fp.substr(0, 8).c_str())
                : wxString::FromUTF8(m.name.c_str());
            wxString label = name + (m.pubkey == selfPub
                ? "  " + TranslationHelper::Tr("syncPending")
                : "  " + TranslationHelper::Tr("syncApproveAsk"));
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            row->Add(new wxStaticText(m_syncPanel, wxID_ANY, label),
                     1, wxALIGN_CENTER_VERTICAL | wxALL, 5);
            if (m.pubkey != selfPub) {
                const std::string key = m.pubkey;
                auto* yes = new wxButton(m_syncPanel, wxID_ANY,
                                         TranslationHelper::Tr("syncApprove"));
                yes->Bind(wxEVT_BUTTON, [this, key](wxCommandEvent&) {
                    SyncEngine::Instance().ApproveMember(key);
                    UpdateSyncPanel();
                });
                auto* no = new wxButton(m_syncPanel, wxID_ANY,
                                        TranslationHelper::Tr("syncDeny"));
                no->Bind(wxEVT_BUTTON, [this, key](wxCommandEvent&) {
                    SyncEngine::Instance().RemoveMember(key);
                    UpdateSyncPanel();
                });
                row->Add(yes, 0, wxALL, 5);
                row->Add(no, 0, wxALL, 5);
            }
            m_syncApproveSizer->Add(row, 0, wxEXPAND);
        }
    }
    m_syncPanel->Layout();
    m_syncPanel->FitInside();
}



