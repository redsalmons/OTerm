#include "ConnectionDialog.h"
#include "TranslationHelper.h"
#include "UiColors.h"
#include "SSHManager.h"
#include "GlobalConfig.h"
#include "sync/SyncEngine.h"
#include "sync/SyncState.h"
#include <wx/filedlg.h>
#include <wx/file.h>
#include <wx/statline.h>
#include <wx/artprov.h>
#include "PaletteChoice.h"

wxDEFINE_EVENT(wxEVT_DEVICE_LIST_UPDATE, wxCommandEvent);

namespace {
enum TreeIcon { kIconGroup = 0, kIconDevice = 1, kIconRoot = 2 };
}

ConnectionDialog::ConnectionDialog(wxWindow* parent, const wxString& title, bool disableConnect, bool modal)
    : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER), m_modal(modal) {

    double dpiScale = GlobalConfig::GetDPIScaleFactor();

    SetSize(wxSize(static_cast<int>(780 * dpiScale), static_cast<int>(540 * dpiScale)));

    wxBoxSizer* mainSizer = new wxBoxSizer(wxVERTICAL);
    m_splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition,
                                    wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_THIN_SASH);
    m_splitter->SetMinimumPaneSize(static_cast<int>(170 * dpiScale));
    m_splitter->SetSashGravity(0.0);
    // The right pane must always fit the whole button row — clamp the sash
    // both while dragging and when the window itself is resized.
    const int minRight = static_cast<int>(390 * dpiScale);
    m_splitter->Bind(wxEVT_SPLITTER_SASH_POS_CHANGING, [this, minRight](wxSplitterEvent& e) {
        const int limit = m_splitter->GetClientSize().GetWidth() - minRight;
        if (e.GetSashPosition() > limit) e.SetSashPosition(limit);
    });
    m_splitter->Bind(wxEVT_SIZE, [this, minRight](wxSizeEvent& e) {
        e.Skip();
        const int limit = m_splitter->GetClientSize().GetWidth() - minRight;
        if (m_splitter->GetSashPosition() > limit) {
            m_splitter->CallAfter([this, limit] { m_splitter->SetSashPosition(limit); });
        }
    });

    // ---- left pane: search + device tree ----
    auto* leftPane = new wxPanel(m_splitter);
    wxBoxSizer* leftSizer = new wxBoxSizer(wxVERTICAL);
    m_searchCtrl = new wxSearchCtrl(leftPane, wxID_ANY, "", wxDefaultPosition,
                                    wxDefaultSize, wxTE_PROCESS_ENTER);
    m_searchCtrl->ShowCancelButton(true);
    m_searchCtrl->SetDescriptiveText(TranslationHelper::Tr("searchPlaceholder"));
    leftSizer->Add(m_searchCtrl, 0, wxEXPAND | wxALL, 8);

    m_tree = new wxTreeCtrl(leftPane, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                   wxTR_HAS_BUTTONS | wxTR_LINES_AT_ROOT |
                                   wxTR_FULL_ROW_HIGHLIGHT | wxTR_SINGLE);
    auto* icons = new wxImageList(16, 16);
    icons->Add(wxArtProvider::GetBitmap(wxART_FOLDER, wxART_LIST, wxSize(16, 16)));
    icons->Add(wxArtProvider::GetBitmap(wxART_EXECUTABLE_FILE, wxART_LIST, wxSize(16, 16)));
    icons->Add(wxArtProvider::GetBitmap(wxART_HARDDISK, wxART_LIST, wxSize(16, 16)));
    m_tree->AssignImageList(icons);
    leftSizer->Add(m_tree, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);
    leftPane->SetSizer(leftSizer);

    // ---- right pane: form ----
    m_formPanel = new wxPanel(m_splitter);
    wxPanel* formPanel = m_formPanel;
    wxBoxSizer* formSizer = new wxBoxSizer(wxVERTICAL);

    wxFlexGridSizer* gridSizer = new wxFlexGridSizer(2, static_cast<int>(8 * dpiScale),
                                                   static_cast<int>(12 * dpiScale));
    gridSizer->AddGrowableCol(1, 1);
    auto field = [&](const char* key) {
        auto* label = new wxStaticText(formPanel, wxID_ANY,
                                       TranslationHelper::Tr(key) + ":");
        gridSizer->Add(label, 0, wxALIGN_RIGHT | wxALIGN_CENTER_VERTICAL);
    };

    field("deviceName");
    m_nameCtrl = new wxTextCtrl(formPanel, wxID_ANY);
    gridSizer->Add(m_nameCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

    field("username");
    m_usernameCtrl = new wxTextCtrl(formPanel, wxID_ANY);
    gridSizer->Add(m_usernameCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

    field("hostAddress");
    m_addressCtrl = new wxTextCtrl(formPanel, wxID_ANY);
    gridSizer->Add(m_addressCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

    // Port and auth method share a row — both are short.
    field("port");
    wxBoxSizer* portSizer = new wxBoxSizer(wxHORIZONTAL);
    m_portCtrl = new wxTextCtrl(formPanel, wxID_ANY, "22");
    m_portCtrl->SetMinSize(wxSize(static_cast<int>(70 * dpiScale), -1));
    portSizer->Add(m_portCtrl, 0, wxALIGN_CENTER_VERTICAL);
    portSizer->AddSpacer(static_cast<int>(12 * dpiScale));
    portSizer->Add(new wxStaticText(formPanel, wxID_ANY,
                                    TranslationHelper::Tr("authMethod") + ":"),
                 0, wxALIGN_CENTER_VERTICAL);
    portSizer->AddSpacer(static_cast<int>(8 * dpiScale));
    m_authChoice = new PaletteChoice(formPanel, wxID_ANY);
    m_authChoice->Append(TranslationHelper::Tr("password"));
    m_authChoice->Append(TranslationHelper::Tr("key"));
    m_authChoice->SetSelection(0);
    m_authChoice->SetMinSize(wxSize(static_cast<int>(120 * dpiScale), -1));
    portSizer->Add(m_authChoice, 1, wxALIGN_CENTER_VERTICAL);
    gridSizer->Add(portSizer, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

    field("deviceGroup");
    m_groupCtrl = new wxTextCtrl(formPanel, wxID_ANY);
    gridSizer->Add(m_groupCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);

    field("passwordKey");
    wxBoxSizer* passwordSizer = new wxBoxSizer(wxHORIZONTAL);
    m_passwordCtrl = new wxTextCtrl(formPanel, wxID_ANY, "", wxDefaultPosition,
                                    wxDefaultSize, wxTE_PASSWORD);
    passwordSizer->Add(m_passwordCtrl, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
    m_keyTextCtrl = new wxTextCtrl(formPanel, wxID_ANY, "", wxDefaultPosition,
                                   wxDefaultSize, wxTE_MULTILINE | wxTE_DONTWRAP);
    m_keyTextCtrl->SetMinSize(wxSize(-1, static_cast<int>(72 * dpiScale)));
    m_keyTextCtrl->SetInitialSize(wxSize(-1, static_cast<int>(72 * dpiScale)));
    m_keyTextCtrl->Hide();
    passwordSizer->Add(m_keyTextCtrl, 1, wxEXPAND);
    m_keyBrowseButton = new wxButton(formPanel, wxID_ANY, TranslationHelper::Tr("browse"));
    m_keyBrowseButton->Hide();
    passwordSizer->Add(m_keyBrowseButton, 0, wxLEFT, 6);
    gridSizer->Add(passwordSizer, 1, wxEXPAND);

    formSizer->Add(gridSizer, 1, wxEXPAND | wxALL, 14);
    formSizer->Add(new wxStaticLine(formPanel, wxID_ANY), 0,
                   wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 8);

    wxBoxSizer* buttonSizer = new wxBoxSizer(wxHORIZONTAL);
    m_deleteButton = new wxButton(formPanel, wxID_DELETE, TranslationHelper::Tr("delete"));
    m_deleteButton->Enable(false);
    buttonSizer->Add(m_deleteButton, 0, wxALL | wxALIGN_CENTER_VERTICAL, 6);
    buttonSizer->AddStretchSpacer();
    buttonSizer->Add(new wxButton(formPanel, wxID_SAVE, TranslationHelper::Tr("save")),
                     0, wxALL | wxALIGN_CENTER_VERTICAL, 6);
    m_connectButton = new wxButton(formPanel, wxID_OK, TranslationHelper::Tr("connect"));
    m_connectButton->Enable(false);
    if (disableConnect) {
        m_connectButton->Hide();
    }
    buttonSizer->Add(m_connectButton, 0, wxALL | wxALIGN_CENTER_VERTICAL, 6);
    buttonSizer->Add(new wxButton(formPanel, wxID_CANCEL, TranslationHelper::Tr("cancel")),
                     0, wxALL | wxALIGN_CENTER_VERTICAL, 6);
    formSizer->Add(buttonSizer, 0, wxEXPAND | wxALL, 8);

    formPanel->SetSizer(formSizer);
    m_splitter->SplitVertically(leftPane, m_formPanel,
                                static_cast<int>(GetSize().GetWidth() * 0.36));
    mainSizer->Add(m_splitter, 1, wxEXPAND);

    SetSizer(mainSizer);
    mainSizer->SetSizeHints(this);
    // The button row must never be clipped — floor the dialog at the sash's
    // initial position plus the button row's minimum width (~390px).
    SetMinSize(wxSize(static_cast<int>(700 * dpiScale), static_cast<int>(440 * dpiScale)));
    Centre();

    LoadConfig();
    RebuildTree();

    Bind(wxEVT_TREE_SEL_CHANGED, &ConnectionDialog::OnTreeSelectionChanged, this, m_tree->GetId());
    Bind(wxEVT_BUTTON, &ConnectionDialog::OnSave, this, wxID_SAVE);
    Bind(wxEVT_BUTTON, &ConnectionDialog::OnConnect, this, wxID_OK);
    Bind(wxEVT_BUTTON, &ConnectionDialog::OnCancel, this, wxID_CANCEL);
    Bind(wxEVT_BUTTON, &ConnectionDialog::OnDelete, this, wxID_DELETE);
    Bind(wxEVT_CHOICE, &ConnectionDialog::OnAuthMethodChanged, this, m_authChoice->GetId());
    Bind(wxEVT_BUTTON, &ConnectionDialog::OnKeyBrowse, this, m_keyBrowseButton->GetId());
    Bind(wxEVT_TEXT, &ConnectionDialog::OnSearch, this, m_searchCtrl->GetId());
    Bind(wxEVT_SEARCHCTRL_CANCEL_BTN, &ConnectionDialog::OnSearch, this, m_searchCtrl->GetId());

    ApplyUiPalette();

    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        event.Skip();
        m_appWasDark = SystemUsesDarkTheme();
        ApplyUiPalette();
        Refresh();
    });
    m_appWasDark = SystemUsesDarkTheme();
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

void ConnectionDialog::ApplyUiPalette() {
    const UiPalette pal = CurrentUiPalette();
    ApplyDarkTitleBar(this);
    SetBackgroundColour(pal.bgWindow);
    if (m_formPanel) m_formPanel->SetBackgroundColour(pal.bgWindow);
    if (m_splitter && m_splitter->GetWindow1()) {
        m_splitter->GetWindow1()->SetBackgroundColour(pal.bgWindow);
    }
    if (m_tree) {
        m_tree->SetBackgroundColour(pal.bgContent);
        m_tree->SetForegroundColour(pal.textPrimary);
        // Generic tree items keep creation-time colours — walk and repaint each.
        std::function<void(wxTreeItemId)> recolor = [&](wxTreeItemId id) {
            if (!id.IsOk()) return;
            m_tree->SetItemTextColour(id, pal.textPrimary);
            m_tree->SetItemBackgroundColour(id, pal.bgContent);
            wxTreeItemIdValue cookie;
            for (wxTreeItemId c = m_tree->GetFirstChild(id, cookie);
                 c.IsOk(); c = m_tree->GetNextChild(id, cookie)) {
                recolor(c);
            }
        };
        recolor(m_tree->GetRootItem());
        m_tree->Refresh();
    }
    if (m_searchCtrl) {
        m_searchCtrl->SetBackgroundColour(pal.bgContent);
        m_searchCtrl->SetForegroundColour(pal.textPrimary);
    }
    for (wxTextCtrl* ctrl : {m_nameCtrl, m_usernameCtrl, m_addressCtrl,
                             m_portCtrl, m_groupCtrl, m_passwordCtrl, m_keyTextCtrl}) {
        if (ctrl) {
            ctrl->SetBackgroundColour(pal.bgContent);
            ctrl->SetForegroundColour(pal.textPrimary);
        }
    }
    if (m_authChoice) {
        m_authChoice->SetBackgroundColour(pal.bgContent);
        m_authChoice->SetForegroundColour(pal.textPrimary);
    }
    // Field labels and buttons are created inline — recolour them on the form.
    if (m_formPanel) {
        for (wxWindow* child : m_formPanel->GetChildren()) {
            if (auto* t = dynamic_cast<wxStaticText*>(child)) {
                t->SetForegroundColour(pal.textSecondary);
            }
            if (auto* b = dynamic_cast<wxButton*>(child)) {
                b->SetBackgroundColour(pal.tabHover);
                b->SetForegroundColour(pal.textPrimary);
            }
        }
    }
    // Primary action gets the accent; destructive action is flagged red.
    if (m_connectButton) {
        m_connectButton->SetBackgroundColour(pal.accent);
        m_connectButton->SetForegroundColour(*wxWHITE);
    }
    if (m_deleteButton) {
        m_deleteButton->SetForegroundColour(wxColour(228, 105, 98));
    }
    // Native controls keep stale pixels until invalidated — repaint the whole
    // subtree so nothing lags one theme behind.
    RepaintUiTree(this);
    Update();
}

void ConnectionDialog::LoadConfig() {
    m_devices = DeviceConfig::LoadFromFile();
}

void ConnectionDialog::SaveConfig() {
    DeviceConfig::SaveToFile(m_devices);
}

void ConnectionDialog::RebuildTree() {
    m_tree->DeleteAllItems();
    const wxString filter = m_searchCtrl->GetValue().Lower();
    m_rootId = m_tree->AddRoot(TranslationHelper::Tr("devices"), kIconRoot, kIconRoot);

    std::map<std::string, wxTreeItemId> pathItems;
    for (size_t i = 0; i < m_devices.size(); ++i) {
        const auto& d = m_devices[i];
        if (!filter.IsEmpty()) {
            wxString hay = wxString::FromUTF8(
                (d.name + " " + d.address + " " + d.username + " " + d.group)).Lower();
            if (!hay.Contains(filter)) continue;
        }

        wxTreeItemId parentId = m_rootId;
        std::string path;
        size_t start = 0;
        const std::string& group = d.group;
        while (start <= group.length()) {
            size_t end = group.find('/', start);
            std::string part = group.substr(start,
                end == std::string::npos ? std::string::npos : end - start);
            start = (end == std::string::npos) ? group.length() + 1 : end + 1;
            if (part.empty()) continue;

            if (!path.empty()) path += "/";
            path += part;
            auto it = pathItems.find(path);
            if (it == pathItems.end()) {
                wxTreeItemId id = m_tree->AppendItem(parentId, part, kIconGroup, kIconGroup);
                it = pathItems.emplace(path, id).first;
            }
            parentId = it->second;
        }
        m_tree->AppendItem(parentId, d.name, kIconDevice, kIconDevice,
                           new DeviceTreeItemData(i));
    }
    m_tree->ExpandAll();
}

void ConnectionDialog::PopulateForm(const DeviceConfig& device) {
    m_nameCtrl->SetValue(device.name);
    m_usernameCtrl->SetValue(device.username);
    m_addressCtrl->SetValue(device.address);
    m_portCtrl->SetValue(device.port);
    m_groupCtrl->SetValue(device.group);
    m_authChoice->SetStringSelection(device.auth_method == "password" ? TranslationHelper::Tr("password") : TranslationHelper::Tr("key"));
    m_passwordCtrl->SetValue(device.password);
    m_keyTextCtrl->SetValue(device.password);
    UpdatePasswordFieldVisibility();
}

void ConnectionDialog::OnTreeSelectionChanged(wxTreeEvent& event) {
    wxTreeItemId itemId = event.GetItem();
    auto* itemData = itemId.IsOk()
        ? dynamic_cast<DeviceTreeItemData*>(m_tree->GetItemData(itemId)) : nullptr;
    if (!itemData || itemData->GetIndex() >= m_devices.size()) {
        // Root or a group — selecting the root is the "new device" entry point.
        m_currentDevice = DeviceConfig();
        PopulateForm(m_currentDevice);
        m_connectButton->Enable(false);
        m_deleteButton->Enable(false);
        return;
    }

    m_currentDevice = m_devices[itemData->GetIndex()];
    PopulateForm(m_currentDevice);
    m_connectButton->Enable(true);
    m_deleteButton->Enable(true);
}

void ConnectionDialog::OnSave(wxCommandEvent& event) {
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

    m_currentDevice.auth_method = m_authChoice->GetValue() == TranslationHelper::Tr("password") ? "password" : "key";

    if (m_currentDevice.auth_method == "key") {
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

    m_currentDevice.name = name.ToStdString();
    m_currentDevice.username = username.ToStdString();
    m_currentDevice.address = address.ToStdString();
    m_currentDevice.port = port.ToStdString();
    m_currentDevice.group = m_groupCtrl->GetValue().ToStdString();

    // Save password or key content based on auth method
    if (m_currentDevice.auth_method == "password") {
        m_currentDevice.password = m_passwordCtrl->GetValue().ToStdString();
    } else {
        wxString keyContent = m_keyTextCtrl->GetValue();
        // Replace Chinese dashes with standard dashes
        keyContent.Replace("——", "-----");
        m_currentDevice.password = DeviceConfig::SanitizeKeyMaterial(keyContent.ToStdString());
    }

    m_currentDevice.modified_at = (long)time(nullptr);

    bool found = false;
    if (!m_currentDevice.id.empty()) {
        for (auto& dev : m_devices) {
            if (dev.id == m_currentDevice.id) {
                dev = m_currentDevice;
                found = true;
                break;
            }
        }
    }
    if (!found) {
        for (auto& dev : m_devices) {
            if (dev.group == m_currentDevice.group && dev.name == m_currentDevice.name) {
                dev = m_currentDevice;
                found = true;
                break;
            }
        }
    }
    if (!found) {
        m_currentDevice.id = m_currentDevice.group + "/" + m_currentDevice.name;
        m_devices.push_back(m_currentDevice);
    }

    SaveConfig();
    RebuildTree();

    // Send event to notify parent window to refresh device list
    wxCommandEvent updateEvent(wxEVT_DEVICE_LIST_UPDATE);
    wxWindow* parent = GetParent();
    if (parent) {
        parent->GetEventHandler()->ProcessEvent(updateEvent);
    }

    // Close dialog with save result
    if (m_modal) {
        EndModal(wxID_SAVE);
    } else {
        SetReturnCode(wxID_SAVE);
        Close();
    }
}

void ConnectionDialog::OnConnect(wxCommandEvent& event) {
    // Reload config to ensure password is decrypted with current master password
    LoadConfig();

    // Find the selected device from the reloaded config
    for (const auto& dev : m_devices) {
        if (dev.id == m_currentDevice.id) {
            m_selectedDevice = dev;
            break;
        }
    }

    // Validate key content if using key authentication
    if (m_selectedDevice.auth_method == "key") {
        if (m_selectedDevice.password.empty()) {
            wxMessageBox(TranslationHelper::Tr("keyContentCannotBeEmpty"), TranslationHelper::Tr("error"), wxOK | wxICON_ERROR);
            return;
        }
    }

    if (m_modal) {
        EndModal(wxID_OK);
    } else {
        SetReturnCode(wxID_OK);
        Close();
    }
}

void ConnectionDialog::OnCancel(wxCommandEvent& event) {
    if (m_modal) {
        EndModal(wxID_CANCEL);
    } else {
        SetReturnCode(wxID_CANCEL);
        Close();
    }
}

void ConnectionDialog::OnDelete(wxCommandEvent& event) {
    wxTreeItemId itemId = m_tree->GetSelection();
    auto* itemData = itemId.IsOk()
        ? dynamic_cast<DeviceTreeItemData*>(m_tree->GetItemData(itemId)) : nullptr;
    if (!itemData || itemData->GetIndex() >= m_devices.size()) {
        // Not a device node (root or group), cannot delete
        return;
    }

    size_t index = itemData->GetIndex();

    wxString msg = wxString::Format(TranslationHelper::Tr("confirmDeleteDevice"),
                                  wxString::FromUTF8(m_devices[index].name.c_str()));
    if (wxMessageBox(msg, TranslationHelper::Tr("delete"), wxYES_NO | wxICON_QUESTION, this) == wxYES) {
        DeviceConfig::DeleteCredential(m_devices[index].id);
        SyncState::Instance().MarkDeleted(m_devices[index].id, (long)time(nullptr));
        m_devices.erase(m_devices.begin() + index);
        SaveConfig();
        RebuildTree();
        
        // Reset current selection / form
        m_currentDevice = DeviceConfig();
        PopulateForm(m_currentDevice);
        m_connectButton->Enable(false);
        m_deleteButton->Enable(false);

        // Send event to notify parent window to refresh device list
        wxCommandEvent updateEvent(wxEVT_DEVICE_LIST_UPDATE);
        wxWindow* parent = GetParent();
        if (parent) {
            parent->GetEventHandler()->ProcessEvent(updateEvent);
        }
    }
}

void ConnectionDialog::OnAuthMethodChanged(wxCommandEvent& event) {
    UpdatePasswordFieldVisibility();
}

void ConnectionDialog::OnKeyBrowse(wxCommandEvent& event) {
    wxFileDialog openFileDialog(this, TranslationHelper::Tr("selectKeyFile"), "",
                                 "", "Key Files (*.pem;*.key;*.ppk)|*.pem;*.key;*.ppk|All files (*.*)|*.*",
                                 wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (openFileDialog.ShowModal() == wxID_CANCEL) {
        return;
    }

    wxString filePath = openFileDialog.GetPath();
    wxFile file(filePath, wxFile::read);
    if (!file.IsOpened()) {
        wxMessageBox(TranslationHelper::Tr("failedToReadKeyFile"), TranslationHelper::Tr("error"), wxOK | wxICON_ERROR);
        return;
    }

    // Read file content
    size_t fileSize = file.Length();
    char* buffer = new char[fileSize + 1];
    file.Read(buffer, fileSize);
    buffer[fileSize] = '\0';
    file.Close();

    wxString keyContent(buffer, wxConvUTF8);
    delete[] buffer;

    m_keyTextCtrl->SetValue(keyContent);
}

void ConnectionDialog::UpdatePasswordFieldVisibility() {
    bool isKeyAuth = m_authChoice->GetValue() == TranslationHelper::Tr("key");
    m_passwordCtrl->Show(!isKeyAuth);
    m_keyTextCtrl->Show(isKeyAuth);
    m_keyBrowseButton->Show(isKeyAuth);
    // The controls live in formPanel's grid — re-layout the pane itself; the
    // dialog-level Layout() only refits the splitter and never reaches here
    // when the pane size is unchanged.
    m_formPanel->Layout();
}

void ConnectionDialog::OnSearch(wxCommandEvent&) {
    RebuildTree();
}
