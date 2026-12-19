#include "AddDeviceDialog.h"
#include "TranslationHelper.h"
#include "GlobalConfig.h"
#include "UiColors.h"
#include <wx/filedlg.h>
#include <wx/textfile.h>
#include "PaletteChoice.h"

AddDeviceDialog::AddDeviceDialog(wxWindow* parent)
    : wxDialog(parent, wxID_ANY, TranslationHelper::Tr("addDevice"), wxDefaultPosition, wxSize(500, 450)) {
    
    const UiPalette pal = CurrentUiPalette();
    SetBackgroundColour(pal.bgWindow);
    
    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);
    
    // Form grid
    wxFlexGridSizer* gridSizer = new wxFlexGridSizer(2, 10, 10);
    gridSizer->AddGrowableCol(1);
    
    // Device Name
    wxStaticText* nameLabel = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("deviceName") + ":");
    nameLabel->SetForegroundColour(pal.textSecondary);
    m_nameCtrl = new wxTextCtrl(this, wxID_ANY);
    m_nameCtrl->SetBackgroundColour(pal.bgSearch);
    m_nameCtrl->SetForegroundColour(pal.textPrimary);
    gridSizer->Add(nameLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 15);
    gridSizer->Add(m_nameCtrl, 1, wxEXPAND);
    
    // Username
    wxStaticText* usernameLabel = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("username") + ":");
    usernameLabel->SetForegroundColour(pal.textSecondary);
    m_usernameCtrl = new wxTextCtrl(this, wxID_ANY);
    m_usernameCtrl->SetBackgroundColour(pal.bgSearch);
    m_usernameCtrl->SetForegroundColour(pal.textPrimary);
    gridSizer->Add(usernameLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 15);
    gridSizer->Add(m_usernameCtrl, 1, wxEXPAND);
    
    // Address
    wxStaticText* addressLabel = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("hostAddress") + ":");
    addressLabel->SetForegroundColour(pal.textSecondary);
    m_addressCtrl = new wxTextCtrl(this, wxID_ANY);
    m_addressCtrl->SetBackgroundColour(pal.bgSearch);
    m_addressCtrl->SetForegroundColour(pal.textPrimary);
    gridSizer->Add(addressLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 15);
    gridSizer->Add(m_addressCtrl, 1, wxEXPAND);
    
    // Port
    wxStaticText* portLabel = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("port") + ":");
    portLabel->SetForegroundColour(pal.textSecondary);
    m_portCtrl = new wxTextCtrl(this, wxID_ANY, "22");
    m_portCtrl->SetBackgroundColour(pal.bgSearch);
    m_portCtrl->SetForegroundColour(pal.textPrimary);
    gridSizer->Add(portLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 15);
    gridSizer->Add(m_portCtrl, 1, wxEXPAND);
    
    // Group
    wxStaticText* groupLabel = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("deviceGroup") + ":");
    groupLabel->SetForegroundColour(pal.textSecondary);
    m_groupCtrl = new wxTextCtrl(this, wxID_ANY);
    m_groupCtrl->SetBackgroundColour(pal.bgSearch);
    m_groupCtrl->SetForegroundColour(pal.textPrimary);
    gridSizer->Add(groupLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 15);
    gridSizer->Add(m_groupCtrl, 1, wxEXPAND);
    
    // Auth Method
    wxStaticText* authLabel = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("authMethod") + ":");
    authLabel->SetForegroundColour(pal.textSecondary);
    m_authChoice = new PaletteChoice(this, wxID_ANY);
    m_authChoice->Append(TranslationHelper::Tr("password"));
    m_authChoice->Append(TranslationHelper::Tr("key"));
    m_authChoice->SetSelection(0);
    m_authChoice->SetBackgroundColour(pal.bgSearch);
    m_authChoice->SetForegroundColour(pal.textPrimary);
    gridSizer->Add(authLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 15);
    gridSizer->Add(m_authChoice, 1, wxEXPAND);
    
    // Password/Key
    wxStaticText* passwordLabel = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("passwordKey") + ":");
    passwordLabel->SetForegroundColour(pal.textSecondary);
    
    wxBoxSizer* passwordSizer = new wxBoxSizer(wxHORIZONTAL);
    m_passwordCtrl = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PASSWORD);
    m_passwordCtrl->SetBackgroundColour(pal.bgSearch);
    m_passwordCtrl->SetForegroundColour(pal.textPrimary);
    
    m_keyTextCtrl = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_DONTWRAP);
    m_keyTextCtrl->SetBackgroundColour(pal.bgSearch);
    m_keyTextCtrl->SetForegroundColour(pal.textPrimary);
    m_keyTextCtrl->Hide();
    
    m_keyBrowseButton = new wxButton(this, wxID_ANY, TranslationHelper::Tr("browse"));
    m_keyBrowseButton->Hide();
    
    passwordSizer->Add(m_passwordCtrl, 1, wxEXPAND);
    passwordSizer->Add(m_keyTextCtrl, 1, wxEXPAND);
    passwordSizer->Add(m_keyBrowseButton, 0, wxLEFT, 5);
    
    gridSizer->Add(passwordLabel, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 10);
    gridSizer->Add(passwordSizer, 1, wxEXPAND);
    
    mainSizer->Add(gridSizer, 1, wxALL | wxEXPAND, 20);
    
    // Buttons
    wxBoxSizer* buttonSizer = new wxBoxSizer(wxHORIZONTAL);
    buttonSizer->AddStretchSpacer();
    
    m_saveButton = new wxButton(this, wxID_SAVE, TranslationHelper::Tr("save"));
    m_saveButton->SetBackgroundColour(pal.accent);
    m_saveButton->SetForegroundColour(*wxWHITE);
    
    wxButton* cancelButton = new wxButton(this, wxID_CANCEL, TranslationHelper::Tr("cancel"));
    cancelButton->SetBackgroundColour(pal.bgHeader);
    cancelButton->SetForegroundColour(pal.textPrimary);
    
    buttonSizer->Add(m_saveButton, 0, wxRIGHT, 10);
    buttonSizer->Add(cancelButton, 0);
    
    mainSizer->Add(buttonSizer, 0, wxALL | wxALIGN_RIGHT, 20);

    SetSizer(mainSizer);
    
    // Bind events
    Bind(wxEVT_BUTTON, &AddDeviceDialog::OnSave, this, wxID_SAVE);
    Bind(wxEVT_BUTTON, &AddDeviceDialog::OnCancel, this, wxID_CANCEL);
    m_authChoice->Bind(wxEVT_CHOICE, &AddDeviceDialog::OnAuthMethodChanged, this);
    m_keyBrowseButton->Bind(wxEVT_BUTTON, &AddDeviceDialog::OnKeyBrowse, this);

    UpdatePasswordFieldVisibility();
    mainSizer->SetSizeHints(this);

    // Re-theme when the OS appearance flips (event delivery is unreliable on
    // Windows, so poll — same pattern as ConnectionDialog).
    m_appWasDark = SystemUsesDarkTheme();
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        event.Skip();
        m_appWasDark = SystemUsesDarkTheme();
        ApplyUiPalette();
        Refresh();
    });
    m_appearanceTimer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        const bool dark = SystemUsesDarkTheme();
        if (dark != m_appWasDark) {
            m_appWasDark = dark;
            ApplyUiPalette();
        }
    }, m_appearanceTimer.GetId());
    m_appearanceTimer.Start(2000);
}

void AddDeviceDialog::ApplyUiPalette() {
    const UiPalette pal = CurrentUiPalette();
    ApplyDarkTitleBar(this);
    SetBackgroundColour(pal.bgWindow);
    // Controls are direct children of the dialog; labels keep the muted colour.
    for (wxWindow* child : GetChildren()) {
        if (auto* t = dynamic_cast<wxStaticText*>(child)) {
            t->SetForegroundColour(pal.textSecondary);
        }
        if (auto* b = dynamic_cast<wxButton*>(child)) {
            if (b == m_saveButton) {
                b->SetBackgroundColour(pal.accent);
                b->SetForegroundColour(*wxWHITE);
            } else {
                b->SetBackgroundColour(pal.bgHeader);
                b->SetForegroundColour(pal.textPrimary);
            }
        }
    }
    for (wxTextCtrl* ctrl : {m_nameCtrl, m_usernameCtrl, m_addressCtrl,
                             m_portCtrl, m_groupCtrl, m_passwordCtrl, m_keyTextCtrl}) {
        if (ctrl) {
            ctrl->SetBackgroundColour(pal.bgSearch);
            ctrl->SetForegroundColour(pal.textPrimary);
        }
    }
    if (m_authChoice) {
        m_authChoice->SetBackgroundColour(pal.bgSearch);
        m_authChoice->SetForegroundColour(pal.textPrimary);
    }
    // Native controls keep stale pixels until invalidated — repaint the whole
    // subtree so nothing lags one theme behind.
    RepaintUiTree(this);
    Update();
}

void AddDeviceDialog::OnSave(wxCommandEvent& event) {
    wxString username = m_usernameCtrl->GetValue().Trim(true).Trim(false);
    wxString address = m_addressCtrl->GetValue().Trim(true).Trim(false);
    wxString port = m_portCtrl->GetValue().Trim(true).Trim(false);

    if (port.IsEmpty()) {
        port = "22";
        m_portCtrl->SetValue(port);
    }

    if (username.IsEmpty()) {
        wxMessageBox(TranslationHelper::Tr("loginNameCannotBeEmpty"), TranslationHelper::Tr("error"), wxOK | wxICON_ERROR);
        return;
    }

    if (address.IsEmpty()) {
        wxMessageBox(TranslationHelper::Tr("hostAddressCannotBeEmpty"), TranslationHelper::Tr("error"), wxOK | wxICON_ERROR);
        return;
    }

    int authSelection = m_authChoice->GetSelection();
    if (authSelection == 1) {
        wxString keyContent = m_keyTextCtrl->GetValue().Trim(true).Trim(false);
        if (keyContent.IsEmpty()) {
            wxMessageBox(TranslationHelper::Tr("keyContentCannotBeEmpty"), TranslationHelper::Tr("error"), wxOK | wxICON_ERROR);
            return;
        }
    }

    wxString name = m_nameCtrl->GetValue().Trim(true).Trim(false);
    if (name.IsEmpty()) {
        name = username + "@" + address;
        m_nameCtrl->SetValue(name);
    }

    m_deviceConfig.name = name.ToStdString();
    m_deviceConfig.username = username.ToStdString();
    m_deviceConfig.address = address.ToStdString();
    m_deviceConfig.port = port.ToStdString();
    m_deviceConfig.group = m_groupCtrl->GetValue().ToStdString();
    
    if (authSelection == 0) {
        m_deviceConfig.auth_method = "password";
        m_deviceConfig.password = m_passwordCtrl->GetValue().ToStdString();
    } else {
        m_deviceConfig.auth_method = "key";
        wxString keyContent = m_keyTextCtrl->GetValue();
        keyContent.Replace("——", "-----");
        m_deviceConfig.password = DeviceConfig::SanitizeKeyMaterial(keyContent.ToStdString());
        m_deviceConfig.key = m_deviceConfig.password;
    }
    
    // Generate ID
    m_deviceConfig.id = std::to_string(std::hash<std::string>{}(m_deviceConfig.name + m_deviceConfig.address));
    
    EndModal(wxID_OK);
}

void AddDeviceDialog::OnCancel(wxCommandEvent& event) {
    EndModal(wxID_CANCEL);
}

void AddDeviceDialog::OnAuthMethodChanged(wxCommandEvent& event) {
    UpdatePasswordFieldVisibility();
}

void AddDeviceDialog::OnKeyBrowse(wxCommandEvent& event) {
    wxFileDialog openFileDialog(this, TranslationHelper::Tr("selectKeyFile"), "", "",
                               "Key files (*.pem, *.key)|*.pem;*.key|All files (*.*)|*.*",
                               wxFD_OPEN | wxFD_FILE_MUST_EXIST);

    if (openFileDialog.ShowModal() == wxID_OK) {
        wxString path = openFileDialog.GetPath();
        wxTextFile file(path);
        if (file.Exists() && file.Open()) {
            wxString content;
            for (size_t i = 0; i < file.GetLineCount(); i++) {
                content += file.GetLine(i) + "\n";
            }
            m_keyTextCtrl->SetValue(content);
            file.Close();
        }
    }
}

void AddDeviceDialog::UpdatePasswordFieldVisibility() {
    int selection = m_authChoice->GetSelection();
    if (selection == 0) {
        // Password
        m_passwordCtrl->Show();
        m_keyTextCtrl->Hide();
        m_keyBrowseButton->Hide();
    } else {
        // Key
        m_passwordCtrl->Hide();
        m_keyTextCtrl->Show();
        m_keyBrowseButton->Show();
    }
    Layout();
}
