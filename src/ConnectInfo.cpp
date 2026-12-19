#include "ConnectInfo.h"

#include <wx/simplebook.h>

#include "ITerminalContainer.h"
#include "SSHTerminalContainer.h"
#include "TermGLCanvas.h"

#include "TerminalPanel.h"

#include "RootPanel.h"

#include "SSHManager.h"

#include "FileTransferTask.h"
#include "UiColors.h"
#include "AsynchronousSFTPTask.h"

#include "TranslationHelper.h"

#include "GlobalConfig.h"

#include "SplitManager.h"
#include "CustomTitleBar.h"

#include <wx/display.h>

#include <nlohmann/json.hpp>

#include <chrono>



wxDEFINE_EVENT(wxEVT_TAB_CLOSE, wxCommandEvent);

wxDEFINE_EVENT(wxEVT_TAB_SELECTED, wxCommandEvent);



ConnectInfo::ConnectInfo(wxWindow* parent, const wxString& label, wxWindow* contentPanel, const DeviceConfig& deviceConfig, bool showCloseButton, bool isLocalTerminal)

    : wxPanel(parent, wxID_ANY), m_contentPanel(contentPanel), m_deviceConfig(deviceConfig),

      m_isActive(false), m_isHovered(false), m_isLocalTerminal(isLocalTerminal), m_terminalThread(nullptr), m_termCanvas(nullptr),

      m_fileTransferDialog(nullptr), m_prevRows(0), m_prevCols(0), m_cachedWidth(0)

    , m_splitManager(std::make_unique<SplitManager>(contentPanel->GetParent())), m_labelEditor(nullptr) {

    // Calculate DPI scale

    double dpiScale = 1.0;

    if (GetHandle()) {

        dpiScale = GetDPIScaleFactor();

    } else {

        int screenNum = wxDisplay::GetFromWindow(this);

        if (screenNum != wxNOT_FOUND) {

            wxDisplay display(screenNum);

            int dpi = display.GetPPI().GetWidth();

            dpiScale = static_cast<double>(dpi) / 96.0;

        }

    }

    if (dpiScale <= 0.0) dpiScale = 1.0;



    // Set tab height to 28px

    int baseTabHeight = 28;

#ifdef __APPLE__

    int scaledTabHeight = baseTabHeight;

#else

    int scaledTabHeight = static_cast<int>(baseTabHeight * dpiScale);

#endif

    // Set minimum height only, let width be set dynamically

    SetMinSize(wxSize(-1, scaledTabHeight));

    

    m_label = new wxStaticText(this, wxID_ANY, label, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);

    m_label->SetForegroundColour(CurrentUiPalette().textPrimary);

#ifdef __APPLE__

    {

        wxFont labelFont = m_label->GetFont();

        int labelPointSize = labelFont.GetPointSize();

        if (labelPointSize > 0) {

            labelFont.SetPointSize(std::max(1, labelPointSize));

            m_label->SetFont(labelFont);

        }

    }

#endif

    m_label->Refresh();

    int baseCloseButtonSize = 20;

#ifdef __APPLE__

    int scaledCloseButtonSize = baseCloseButtonSize;

#else

    int scaledCloseButtonSize = static_cast<int>(baseCloseButtonSize * dpiScale);

#endif

    m_closeButton = new wxButton(this, wxID_ANY, "x", wxDefaultPosition, wxSize(scaledCloseButtonSize, scaledCloseButtonSize), wxBORDER_NONE);

    m_closeButton->Show(showCloseButton);



    wxBoxSizer* h_sizer = new wxBoxSizer(wxHORIZONTAL);

    int slant = 10;

    int padding = 12; // Adequate padding to stay away from slanted borders

    if (!showCloseButton) {

        // Homepage tab: left padding, stretch spacer, label, stretch spacer, right padding

        h_sizer->AddSpacer(slant + padding);

        h_sizer->AddStretchSpacer(1);

        h_sizer->Add(m_label, 0, wxALIGN_CENTER_VERTICAL);

        h_sizer->AddStretchSpacer(1);

        h_sizer->AddSpacer(slant + padding);

    } else {

        // Left padding, label, stretch spacer, close button, right padding

        h_sizer->AddSpacer(slant + padding);

        h_sizer->Add(m_label, 0, wxALIGN_CENTER_VERTICAL);

        h_sizer->AddStretchSpacer(1); // Spacer in between label and close button

        h_sizer->Add(m_closeButton, 0, wxALIGN_CENTER_VERTICAL);

        h_sizer->AddSpacer(slant + padding);

    }



    wxBoxSizer* v_sizer = new wxBoxSizer(wxVERTICAL);

    v_sizer->AddStretchSpacer(1);

    v_sizer->Add(h_sizer, 0, wxEXPAND);

    v_sizer->AddStretchSpacer(1);

    SetSizer(v_sizer);



    // Bind events for all tabs (including non-terminal tabs like Dashboard)

    SetBackgroundStyle(wxBG_STYLE_PAINT);

    Bind(wxEVT_PAINT, &ConnectInfo::OnPaint, this);

    Bind(wxEVT_ENTER_WINDOW, &ConnectInfo::OnEnter, this);

    Bind(wxEVT_LEAVE_WINDOW, &ConnectInfo::OnLeave, this);

    m_closeButton->Bind(wxEVT_BUTTON, &ConnectInfo::OnClose, this);

    Bind(wxEVT_LEFT_DOWN, &ConnectInfo::OnSelected, this);

    Bind(wxEVT_MOTION, &ConnectInfo::OnDragMotion, this);

    Bind(wxEVT_LEFT_UP, &ConnectInfo::OnDragEnd, this);

    m_label->Bind(wxEVT_LEFT_DOWN, &ConnectInfo::OnSelected, this);

    m_label->Bind(wxEVT_LEFT_DCLICK, &ConnectInfo::OnLabelDoubleClick, this);

    Bind(wxEVT_SIZE, &ConnectInfo::OnSize, this);

    Bind(wxEVT_COMMAND_MENU_SELECTED, &ConnectInfo::OnFileTransferRequest, this);
    Bind(wxEVT_FILE_TRANSFER_REQUEST, &ConnectInfo::OnFileTransferRequest, this);

    Bind(wxEVT_FILE_TRANSFER_PROGRESS, &ConnectInfo::OnFileTransferProgress, this);

    Bind(wxEVT_FILE_TRANSFER_COMPLETE, &ConnectInfo::OnFileTransferComplete, this);



    // Find TermGLCanvas from content panel (which should be a TerminalPanel)

    m_termCanvas = nullptr;

    if (m_contentPanel) {

        // Initialize SplitManager with the TerminalPanel for internal split management

        TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);

        if (panel) {

            SSH_LOG("ConnectInfo: Found TerminalPanel, initializing SplitManager");

            m_splitManager->Initialize(std::shared_ptr<ISplitable>(panel, [](TerminalPanel*) {}));

            m_termCanvas = panel->GetCanvas();

            

            // Set split callback on SplitManager so new panels get it too

            m_splitManager->SetSplitCallback([this](wxSplitMode mode, TerminalPanel* sourcePanel) {

                SSH_LOG("ConnectInfo: split_callback called with mode=" << mode << " sourcePanel=" << sourcePanel);

                HandleSplit(mode, sourcePanel);

            });

            m_splitManager->SetCloseCallback([this](TerminalPanel* sourcePanel) {
                SSH_LOG("ConnectInfo: close_callback called with sourcePanel=" << sourcePanel);
                HandleClosePanel(sourcePanel);
            });

            m_splitManager->SetContentPanelChangedCallback([this](wxWindow* newPanel) {
                m_contentPanel = newPanel;
            });

            // 閲嶆柊璁剧疆 root panel 鐨?callbacks锛堝洜涓?Initialize 鏃?callbacks 杩樻病璁剧疆锛?
            m_splitManager->ApplySplitCallbackToPanel(panel);
            SSH_LOG("ConnectInfo: root panel callbacks reapplied after SetCloseCallback");

            

            if (m_termCanvas) {

                SSH_LOG("ConnectInfo: Got canvas from TerminalPanel");

            }

        }

    } else {

        SSH_LOG("ConnectInfo: ERROR - m_contentPanel is null");

    }

    

    SSH_LOG("ConnectInfo: Found TermGLCanvas: " << m_termCanvas);



    if (!m_termCanvas) {

        SSH_LOG("ConnectInfo: TermGLCanvas not found - this is a non-terminal tab (e.g., Dashboard or RootPanel)");

        // For non-terminal tabs (like Dashboard or RootPanel), don't create TerminalThread

        return;

    }

    SSH_LOG("ConnectInfo: TermGLCanvas cast successful");


    // Calculate initial vterm size based on TermGLCanvas size and configured font

    int initialRows = 30;

    int initialCols = 80;

    if (m_termCanvas) {

        wxSize canvasSize = m_termCanvas->GetSize();



        // Use the canvas's platform scaling for both layout and cell sizing.
        float dpiScale = m_termCanvas->GetTerminalScale();
        int terminalFontSize = m_termCanvas->GetTerminalFontSize();
        const float coordinateScale = m_termCanvas->GetTerminalScale(TermGLCanvas::ScaleUsage::Coordinates);
        canvasSize = wxSize(wxRound(canvasSize.x * coordinateScale), wxRound(canvasSize.y * coordinateScale));



        // Calculate cell size based on font size

        int cellWidth = terminalFontSize / 2;

        int cellHeight = terminalFontSize;



        // Ensure minimum cell size

        if (cellWidth < 6) cellWidth = 6;

        if (cellHeight < 12) cellHeight = 12;



        // Account for margins (8px left/right, 4px top/bottom, DPI-scaled)

        int margin_x = static_cast<int>(8 * dpiScale);

        int margin_y = static_cast<int>(4 * dpiScale);



        int availableHeight = canvasSize.GetHeight() - margin_y * 2;

        int availableWidth = canvasSize.GetWidth() - margin_x * 2;

        if (availableHeight < 100) availableHeight = 100;

        if (availableWidth < 100) availableWidth = 100;



        initialRows = availableHeight / cellHeight;

        initialCols = availableWidth / cellWidth;

        if (initialRows < 10) initialRows = 10;

        if (initialCols < 40) initialCols = 40;

        SSH_LOG("ConnectInfo: Canvas size: " << canvasSize.GetWidth() << "x" << canvasSize.GetHeight()

                << ", Terminal font size: " << terminalFontSize

                << ", Cell size: " << cellWidth << "x" << cellHeight

                << ", Initial vterm size calculated: " << initialRows << "x" << initialCols);

    }



    // Set scroll callback to scroll vterm history (shared for both terminal types)

    if (m_termCanvas) {

        m_termCanvas->SetScrollCallback([this](int lines) {
            TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
            ITerminalContainer* container = panel ? panel->GetTerminalContainer() : nullptr;
            if (container) {
                container->Scroll(lines);
            }

        });

        // Set mouse callback for vi mouse mode (X10 protocol)

        m_termCanvas->SetMouseCallback([this](int row, int col, int button) {
            TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
            ITerminalContainer* container = panel ? panel->GetTerminalContainer() : nullptr;
            bool inAltScreen = container ? container->IsInAlternateScreen() : false;

            if (inAltScreen) {

                // X10 mouse protocol: \x1b[M<btn><col><row>

                // btn: 0=left, 1=middle, 2=right

                // col: column + 33 (ASCII '!' is 33)

                // row: row + 33

                char seq[6];

                seq[0] = '\x1b';

                seq[1] = '[';

                seq[2] = 'M';

                seq[3] = static_cast<char>(button + 32);

                seq[4] = static_cast<char>(col + 33);

                seq[5] = static_cast<char>(row + 33);

                std::string seq_str(seq, 6);

                TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
                ITerminalContainer* container = panel ? panel->GetTerminalContainer() : nullptr;
                if (container) {
                    container->QueueInput(seq_str);
                }

            }

        });

    }



    // Create appropriate thread based on terminal type

    if (m_isLocalTerminal) {
        TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
        if (panel) {
            // Use the panel's EventProxy
            m_eventProxy = panel->GetEventProxy();
            SSH_LOG("ConnectInfo: Using EventProxy from TerminalPanel");
        } else {
            // Fallback for non-TerminalPanel content (should not happen in current architecture)
            m_eventProxy = std::make_shared<EventProxy>();
            m_eventProxy->SetTarget(m_termCanvas);
            m_eventProxy->SetDamageCallback([this](int rows, int cols, int cursor_row, int cursor_col, int first_nonempty_char) {
                if (m_termCanvas) {
                    m_termCanvas->Refresh();
                }
            });
        }

        // Set keyboard callback to send input to local container
        if (m_termCanvas) {
            SSH_LOG("ConnectInfo: Setting key callback for local terminal");
            m_termCanvas->SetKeyCallback([this](const char* data, int length) {
                SSH_LOG("ConnectInfo key callback: len=" << length << " first=" << (int)(unsigned char)data[0]);
                TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
                ITerminalContainer* container = panel ? panel->GetTerminalContainer() : nullptr;
                if (container) {
                    container->QueueInput(std::string(data, length));
                    if (container->GetScrollOffset() > 0) {
                        container->ResetScrollToBottom();
                        if (panel) {
                            panel->UpdateCanvasFromTerminal();
                        }
                    }
                }
            });
            
            // Set split callback
            m_termCanvas->SetSplitCallback([this](wxSplitMode mode, TerminalPanel* sourcePanel) {
                SSH_LOG("ConnectInfo: split_callback called with mode=" << mode << " sourcePanel=" << sourcePanel);
                HandleSplit(mode, sourcePanel);
            });
        }
    } else {
        // Create EventProxy for SSH terminal
        TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
        if (panel) {
            m_eventProxy = panel->GetEventProxy();
            SSH_LOG("ConnectInfo: Using EventProxy from TerminalPanel for SSH");
        } else {
            m_eventProxy = std::make_shared<EventProxy>();
            m_eventProxy->SetTarget(m_termCanvas);
        }

        // Set damage callback to trigger UI refresh
        m_eventProxy->SetDamageCallback([this](int rows, int cols, int cursor_row, int cursor_col, int first_nonempty_char) {
            TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
            if (panel) {
                // Directly update panel
                panel->UpdateCanvasFromTerminal();
            } else if (m_termCanvas) {
                // Fallback to canvas
                m_termCanvas->Refresh();
            }
        });

        

        // Create SSHTerminalContainer for SSH
        auto sshContainer = std::make_unique<SSHTerminalContainer>(initialRows, initialCols, m_deviceConfig);

        if (panel) {
            panel->SetTerminalContainer(std::move(sshContainer));
            panel->SetupCanvasConnection();
        }

        SSH_LOG("ConnectInfo: SSHTerminalContainer created");

        // Note: Key callback is now set in TerminalPanel::SetupCanvasConnection
        // which includes upload/download command detection
            
        // Set split callback
        if (m_termCanvas) {
            m_termCanvas->SetSplitCallback([this](wxSplitMode mode, TerminalPanel* sourcePanel) {
                SSH_LOG("ConnectInfo: split_callback called with mode=" << mode << " sourcePanel=" << sourcePanel);
                HandleSplit(mode, sourcePanel);
            });
        }

    }

}

void ConnectInfo::HandleClosePanel(TerminalPanel* sourcePanel) {
    SSH_LOG("ConnectInfo::HandleClosePanel called with sourcePanel=" << sourcePanel);
    
    if (!sourcePanel) {
        SSH_LOG("ERROR: sourcePanel is null");
        return;
    }
    
    m_splitManager->Close(sourcePanel);
}

void ConnectInfo::ShowFileTransferDialog() {
    SSH_LOG("ConnectInfo::ShowFileTransferDialog called");
    
    // Update our device config from the active SSHTerminalContainer (including split panels)
    auto findSSHContainer = [](SplitNode* node, auto& self) -> SSHTerminalContainer* {
        if (!node) return nullptr;
        if (node->type == SplitNodeType::Leaf) {
            if (auto* p = dynamic_cast<TerminalPanel*>(node->content.get())) {
                if (auto* ssh = dynamic_cast<SSHTerminalContainer*>(p->GetTerminalContainer())) {
                    return ssh;
                }
            }
            return nullptr;
        }
        if (auto* left = self(node->left.get(), self)) return left;
        return self(node->right.get(), self);
    };

    SSHTerminalContainer* sshContainer = nullptr;
    if (m_splitManager && m_splitManager->GetTree()) {
        sshContainer = findSSHContainer(m_splitManager->GetTree()->GetRoot(), findSSHContainer);
    }
    if (!sshContainer) {
        if (auto* panel = dynamic_cast<TerminalPanel*>(m_contentPanel)) {
            sshContainer = dynamic_cast<SSHTerminalContainer*>(panel->GetTerminalContainer());
        }
    }
    if (sshContainer) {
        m_deviceConfig = sshContainer->GetDeviceConfig();
        SSH_LOG("ConnectInfo::ShowFileTransferDialog: updated m_deviceConfig from SSHTerminalContainer (username=" << m_deviceConfig.username << ", address=" << m_deviceConfig.address << ")");
    }
    
    if (!m_fileTransferDialog) {
        m_fileTransferDialog = new FileTransferDialog(this,
            TranslationHelper::Tr("fileTransfer"),
            m_deviceConfig);
    } else {
        m_fileTransferDialog->SetDeviceConfig(m_deviceConfig);
        m_fileTransferDialog->Show();
        m_fileTransferDialog->Raise();
    }
}


void ConnectInfo::Connect() {
    if (!m_isLocalTerminal) {
        TerminalPanel* panel = dynamic_cast<TerminalPanel*>(m_contentPanel);
        if (panel && panel->GetTerminalContainer()) {
            auto sshContainer = dynamic_cast<SSHTerminalContainer*>(panel->GetTerminalContainer());
            if (sshContainer) {
                sshContainer->Connect();
                SSH_LOG("ConnectInfo: SSHTerminalContainer Connect() called");
            }
        }
    }
}





void ConnectInfo::OnFileTransferRequest(wxCommandEvent& event) {
    // Debug log (disabled)
    // std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    // if (f.is_open()) f << "[CONNECTINFO] OnFileTransferRequest called, event.GetInt()=" << event.GetInt() << std::endl;
    
    // Handle upload/download command detection from SSH terminal
    if (event.GetInt() == 2) {
        wxString command = event.GetString();
        SSH_LOG("File transfer request for command: " << command.ToStdString());
        // if (f.is_open()) f << "[CONNECTINFO] Calling ShowFileTransferDialog for command: " << command.ToStdString() << std::endl;
        ShowFileTransferDialog();
        return;
    }

    wxString json = event.GetString();

    SSH_LOG("File Transfer Request: " << json);

    

    try {

        nlohmann::json j = nlohmann::json::parse(json.ToStdString());

        std::string deviceId = j["device_id"];

        

        // Check if the device ID matches this ConnectInfo

        if (deviceId != m_deviceConfig.id) {

            SSH_LOG("Device ID mismatch: " << deviceId << " != " << m_deviceConfig.id);

            return;

        }

        

        // Parse task and queue it asynchronously
        FileTransferTask task = FileTransferTask::fromJson(j);
        task.status = "pending";
        task.progress = 0;
        task.result = "";

        SSH_LOG("Task created - ID: " << task.id << " Size: " << task.size << " Action: " << task.action);
        
        // Persist the new task to task.json BEFORE queuing the task
        wxString workspaceDir = wxString::FromUTF8(GlobalConfig::GetWorkspacePath().c_str());
        wxString wxDeviceId = wxString::FromUTF8(m_deviceConfig.id.c_str());
        wxDeviceId.Replace("/", "_"); // Replace slashes with underscores
        wxString deviceDir = workspaceDir + wxFileName::GetPathSeparator() + wxDeviceId;
        wxString taskFilePath = deviceDir + wxFileName::GetPathSeparator() + "task.json";
        
        // Load existing task file or create new one
        FileTransferTaskList taskList;
        std::ifstream file(taskFilePath.ToStdString());
        if (file.is_open()) {
            try {
                nlohmann::json j;
                file >> j;
                file.close();
                taskList = FileTransferTaskList::fromJson(j);
            } catch (const std::exception& e) {
                SSH_LOG("Failed to load task list: " << e.what());
                file.close();
                taskList.device_id = m_deviceConfig.id;
            }
        } else {
            taskList.device_id = m_deviceConfig.id;
        }
        
        // Add new task to list
        taskList.tasks.push_back(task);
        
        // Ensure device directory exists
        wxFileName::Mkdir(deviceDir, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
        
        // Save updated task list
        try {
            nlohmann::json j = taskList.to_json();
            std::ofstream outfile(taskFilePath.ToStdString());
            if (outfile.is_open()) {
                outfile << j.dump(4);
                outfile.close();
                SSH_LOG("New task saved to task.json: " << task.id);
            } else {
                SSH_LOG("Failed to open task file for writing: " << taskFilePath.ToStdString());
            }
        } catch (const std::exception& e) {
            SSH_LOG("Failed to save task list: " << e.what());
        }

        if (m_fileTransferDialog) {
            wxCommandEvent refreshEvt(wxEVT_FILE_TRANSFER_PROGRESS);
            nlohmann::json pj;
            pj["id"] = task.id;
            pj["progress"] = 0;
            pj["status"] = "pending";
            refreshEvt.SetString(pj.dump().c_str());
            wxQueueEvent(m_fileTransferDialog, refreshEvt.Clone());
        }

        AsynchronousSFTPTask::QueueTransferTask(this, m_deviceConfig, task);
        SSH_LOG("Task queued asynchronously: " << task.id);

        

    } catch (const std::exception& e) {

        SSH_LOG("Failed to parse file transfer request: " << e.what());

    }

}



void ConnectInfo::OnFileTransferProgress(wxCommandEvent& event) {

    wxString json = event.GetString();

    // Parse and update task file first so FileTransferDialog reads updated state
    try {
        nlohmann::json j = nlohmann::json::parse(json.ToStdString());
        std::string taskId = j["id"];
        int progress = j["progress"];
        std::string status = j["status"];
        UpdateTaskFile(wxString::FromUTF8(taskId.c_str()), progress, wxString::FromUTF8(status.c_str()));
    } catch (const std::exception& e) {
        SSH_LOG("Failed to parse file transfer progress: " << e.what());
    }

    // Forward event to FileTransferDialog if it exists
    if (m_fileTransferDialog) {
        wxQueueEvent(m_fileTransferDialog, event.Clone());
    }
}



void ConnectInfo::OnFileTransferComplete(wxCommandEvent& event) {

    wxString json = event.GetString();

    SSH_LOG("File Transfer Complete: " << json);

    // Parse and update task file first so FileTransferDialog reads updated state
    try {
        nlohmann::json j = nlohmann::json::parse(json.ToStdString());
        std::string taskId = j["id"];
        int progress = j["progress"];
        std::string status = j["status"];
        std::string result = j.value("result", "");
        UpdateTaskFile(wxString::FromUTF8(taskId.c_str()), progress, wxString::FromUTF8(status.c_str()), wxString::FromUTF8(result.c_str()));
    } catch (const std::exception& e) {
        SSH_LOG("Failed to parse file transfer complete: " << e.what());
    }

    // Forward event to FileTransferDialog if it exists
    if (m_fileTransferDialog) {
        SSH_LOG("Forwarding complete event to FileTransferDialog");
        wxQueueEvent(m_fileTransferDialog, event.Clone());
    } else {
        SSH_LOG("FileTransferDialog is null, cannot forward event");
    }
}

void ConnectInfo::UpdateTaskFile(const wxString& taskId, int progress, const wxString& status, const wxString& result) {
    // Get task file path
    wxString workspaceDir = wxString::FromUTF8(GlobalConfig::GetWorkspacePath().c_str());
    wxString wxDeviceId = wxString::FromUTF8(m_deviceConfig.id.c_str());
    wxDeviceId.Replace("/", "_"); // Replace slashes with underscores
    wxString deviceDir = workspaceDir + wxFileName::GetPathSeparator() + wxDeviceId;
    wxString taskFilePath = deviceDir + wxFileName::GetPathSeparator() + "task.json";
    
    // Check throttling - only update disk if 2 seconds have passed since last update
    // Bypass throttling for completion events, initial processing transition, and first updates
    bool bypassThrottle = (status == "completed" || status == "failed" || (status == "processing" && progress == 0));
    auto now = std::chrono::steady_clock::now();
    auto it = m_lastTaskUpdateTime.find(taskId);
    
    if (!bypassThrottle && it != m_lastTaskUpdateTime.end()) {
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(now - it->second).count();
        if (elapsed < 500) { // Less than 500ms
            // Skip disk write
            return;
        }
    }
    
    // Update last update time
    m_lastTaskUpdateTime[taskId] = now;
    
    // Load existing task file
    FileTransferTaskList taskList;
    std::ifstream file(taskFilePath.ToStdString());
    if (file.is_open()) {
        try {
            nlohmann::json j;
            file >> j;
            file.close();
            taskList = FileTransferTaskList::fromJson(j);
        } catch (const std::exception& e) {
            file.close();
            return;
        }
    } else {
        taskList.device_id = m_deviceConfig.id;
    }
    
    // Find and update the task (search from newest to oldest)
    bool taskFound = false;
    for (auto itTask = taskList.tasks.rbegin(); itTask != taskList.tasks.rend(); ++itTask) {
        auto& task = *itTask;
        if (wxString::FromUTF8(task.id.c_str()) == taskId) {
            task.progress = progress;
            task.status = status.ToStdString();
            if (!result.IsEmpty()) {
                task.result = result.ToStdString();
            }
            taskFound = true;
            break;
        }
    }
    
    if (!taskFound) {
        return;
    }
    
    // Ensure device directory exists
    wxFileName::Mkdir(deviceDir, wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    
    // Save updated task list
    try {
        nlohmann::json j = taskList.to_json();
        std::ofstream outfile(taskFilePath.ToStdString());
        if (outfile.is_open()) {
            outfile << j.dump(4);
            outfile.close();
        }
    } catch (const std::exception& e) {
    }
}



void ConnectInfo::UpdateVTermSize(int rows, int cols) {

    // This method is no longer needed with TerminalThread architecture

    // Resize is handled in OnSize by the thread itself

    SSH_LOG("ConnectInfo::UpdateVTermSize called - deprecated in thread architecture");

}



void ConnectInfo::SetActive(bool active) {

    m_isActive = active;

    Refresh();

}



wxWindow* ConnectInfo::GetContentPanel() const {
    if (m_splitManager) {
        wxWindow* leafWin = m_splitManager->GetFirstLeafWindow();
        if (leafWin) {
            return leafWin;
        }
    }
    return m_contentPanel;
}



DeviceConfig ConnectInfo::GetDeviceConfig() const {

    return m_deviceConfig;

}



int ConnectInfo::GetPreferredWidth() const {

    double dpiScale = 1.0;

    if (GetHandle()) {

        dpiScale = GetDPIScaleFactor();

    }

    if (dpiScale <= 0.0) dpiScale = 1.0;



    wxClientDC dc(const_cast<ConnectInfo*>(this));

    wxSize textSize = dc.GetTextExtent(m_label->GetLabel());

    

    int slant = 10;

    int padding = 12;



    if (m_closeButton && m_closeButton->IsShown()) {

        // Use actual button size instead of hardcoded value
        int closeButtonWidth = m_closeButton->GetSize().GetWidth();
        if (closeButtonWidth <= 0) {
            // Fallback to hardcoded size if button size is not available
            int baseCloseButtonSize = 20;
#ifdef __APPLE__
            closeButtonWidth = baseCloseButtonSize;
#else
            closeButtonWidth = static_cast<int>(baseCloseButtonSize * dpiScale);
#endif
        }

        // Left slant + Left padding + text + middle spacing (e.g. 15px minimum) + close btn + Right padding + Right slant

        m_cachedWidth = slant + padding + textSize.GetWidth() + 15 + closeButtonWidth + padding + slant;

    } else {

        // No close button (e.g. Home tab)

        m_cachedWidth = slant + padding + textSize.GetWidth() + padding + slant;

    }

    return m_cachedWidth;

}



void ConnectInfo::OnPaint(wxPaintEvent& event)

{

    wxPaintDC dc(this);

    wxSize size = GetSize();

    int slant = 10;



    wxPoint points[4];

    points[0] = wxPoint(0, size.y);

    points[1] = wxPoint(slant, 0);

    points[2] = wxPoint(size.x - slant, 0);

    points[3] = wxPoint(size.x, size.y);



    const UiPalette pal = CurrentUiPalette();
    wxColour backgroundColour;
    wxColour textColour = pal.textPrimary;

    wxColour borderColour = pal.tabBorder;



    if (m_isActive) {

        backgroundColour = pal.accent;
        textColour = wxColour(255, 255, 255);

    } else if (m_isHovered) {

        backgroundColour = pal.tabHover;

    } else {

        backgroundColour = pal.tabIdle;

    }



    dc.SetBackground(wxBrush(pal.titleBg));

    dc.Clear();



    dc.SetBrush(wxBrush(backgroundColour));

    dc.SetPen(wxPen(borderColour, 1));

    dc.DrawPolygon(4, points);



    // Draw bottom line to ensure it extends to the bottom edge

    dc.SetPen(wxPen(borderColour, 1));

    dc.DrawLine(0, size.y - 1, size.x, size.y - 1);



    m_label->SetBackgroundColour(backgroundColour);

    m_label->SetForegroundColour(textColour);

    m_closeButton->SetBackgroundColour(backgroundColour);

    m_closeButton->SetForegroundColour(textColour);



    event.Skip();

}



void ConnectInfo::OnEnter(wxMouseEvent& event) {

    m_isHovered = true;

    Refresh();

}



void ConnectInfo::OnLeave(wxMouseEvent& event) {

    m_isHovered = false;

    Refresh();

}



void ConnectInfo::OnClose(wxCommandEvent& event) {
    // Stop event propagation to prevent parent from handling the button click
    event.StopPropagation();

    // Send close event with this tab as the event object (asynchronous to avoid use-after-free)
    wxCommandEvent closeEvent(wxEVT_TAB_CLOSE, GetId());
    closeEvent.SetEventObject(this);
    wxPostEvent(GetParent(), closeEvent);
}



void ConnectInfo::OnSelected(wxMouseEvent& event) {

    m_dragStartScreenPos = wxGetMousePosition();
    m_dragPending = true;
    m_dragging = false;
    CaptureMouse();

    wxCommandEvent selectedEvent(wxEVT_TAB_SELECTED, GetId());

    selectedEvent.SetEventObject(this);

    wxPostEvent(GetParent(), selectedEvent);

}

void ConnectInfo::OnDragMotion(wxMouseEvent& event) {
    if (!m_dragPending) {
        event.Skip();
        return;
    }

    wxPoint screenPos = wxGetMousePosition();
    if (!m_dragging) {
        int dx = screenPos.x - m_dragStartScreenPos.x;
        int dy = screenPos.y - m_dragStartScreenPos.y;
        if (dx * dx + dy * dy < 36) {
            return;
        }
        m_dragging = true;
    }

    CustomTitleBar* titleBar = dynamic_cast<CustomTitleBar*>(GetParent());
    if (titleBar) {
        titleBar->HandleTabDragMove(this, screenPos);
    }
    event.Skip();
}

void ConnectInfo::OnDragEnd(wxMouseEvent& event) {
    if (m_dragging) {
        CustomTitleBar* titleBar = dynamic_cast<CustomTitleBar*>(GetParent());
        if (titleBar) {
            titleBar->HandleTabDragEnd();
        }
    }
    m_dragPending = false;
    m_dragging = false;
    if (HasCapture()) {
        ReleaseMouse();
    }
    event.Skip();
}

void ConnectInfo::OnLabelDoubleClick(wxMouseEvent& event) {
    event.Skip();
    
    // Store current label for rollback if empty
    wxString currentLabel = m_label->GetLabel();
    
    // Get label position and size
    wxRect labelRect = m_label->GetRect();
    
    // Create text editor
    m_labelEditor = new wxTextCtrl(this, wxID_ANY, currentLabel, 
                                   labelRect.GetPosition(), labelRect.GetSize(),
                                   wxTE_PROCESS_ENTER | wxBORDER_NONE);
    
    // Match label appearance
    const UiPalette pal = CurrentUiPalette();
    m_labelEditor->SetForegroundColour(m_isActive ? wxColour(255, 255, 255) : pal.textPrimary);
    m_labelEditor->SetBackgroundColour(m_isActive ? pal.accent : pal.tabIdle);
    wxFont labelFont = m_label->GetFont();
    m_labelEditor->SetFont(labelFont);
    
    // Hide label and show editor
    m_label->Hide();
    m_labelEditor->Show();
    m_labelEditor->SetFocus();
    m_labelEditor->SelectAll();
    
    // Bind events
    m_labelEditor->Bind(wxEVT_TEXT_ENTER, &ConnectInfo::OnLabelTextEnter, this);
    m_labelEditor->Bind(wxEVT_KILL_FOCUS, &ConnectInfo::OnLabelTextKillFocus, this);
}

void ConnectInfo::OnLabelTextEnter(wxCommandEvent& event) {
    if (m_labelEditor) {
        wxString newLabel = m_labelEditor->GetValue().Trim();
        wxString oldLabel = m_label->GetLabel();
        
        // If empty, use old label
        if (newLabel.IsEmpty()) {
            newLabel = oldLabel;
        }
        
        // Update label
        m_label->SetLabel(newLabel);
        
        // Cleanup editor - use CallAfter for delayed destruction to avoid re-entrancy crash
        wxTextCtrl* editorToDestroy = m_labelEditor;
        m_labelEditor = nullptr; // Immediately set to null to prevent re-entrancy
        
        editorToDestroy->Unbind(wxEVT_TEXT_ENTER, &ConnectInfo::OnLabelTextEnter, this);
        editorToDestroy->Unbind(wxEVT_KILL_FOCUS, &ConnectInfo::OnLabelTextKillFocus, this);
        
        // Use CallAfter to safely destroy after event processing completes
        CallAfter([editorToDestroy, this]() {
            if (editorToDestroy) {
                editorToDestroy->Destroy();
                m_label->Show(); // Show label after editor is destroyed
            }
        });
        
        // Update notebook page text directly to avoid deadlock
        wxWindow* parent = GetParent();
        if (parent) {
            wxSimplebook* notebook = nullptr;
            
            // Find the notebook by walking up the parent chain
            wxWindow* current = parent;
            while (current) {
                notebook = dynamic_cast<wxSimplebook*>(current);
                if (notebook) break;
                current = current->GetParent();
            }
            
            if (notebook && m_contentPanel) {
                // Find the notebook page index for this content panel
                int pageIndex = wxNOT_FOUND;
                for (size_t i = 0; i < notebook->GetPageCount(); ++i) {
                    if (notebook->GetPage(i) == m_contentPanel) {
                        pageIndex = i;
                        break;
                    }
                }
                
                if (pageIndex != wxNOT_FOUND) {
                    notebook->SetPageText(pageIndex, newLabel);
                }
            }
            
            // Notify parent to relayout tabs
            wxCommandEvent layoutEvent(wxEVT_COMMAND_MENU_SELECTED, wxID_ANY);
            layoutEvent.SetInt(1); // Flag to indicate tab label changed
            wxPostEvent(parent, layoutEvent);
        }
    }
}

void ConnectInfo::OnLabelTextKillFocus(wxFocusEvent& event) {
    // Re-entrancy guard - only process if editor still exists
    if (!m_labelEditor) {
        return;
    }
    
    // Treat focus loss same as Enter
    wxCommandEvent cmdEvent;
    OnLabelTextEnter(cmdEvent);
    
    // Don't call event.Skip() - we've manually handled all cleanup
    // Calling Skip() would pass the event to system-level focus handling,
    // which conflicts with our manual destruction of the control
}



void ConnectInfo::OnSize(wxSizeEvent& event) {
    event.Skip();
}



void ConnectInfo::HandleSplit(wxSplitMode mode, TerminalPanel* sourcePanel) {

    SSH_LOG("ConnectInfo::HandleSplit called with mode=" << mode << " sourcePanel=" << sourcePanel);

    

    SplitTree* tree = m_splitManager->GetTree();

    if (!tree || !tree->GetRoot()) {

        SSH_LOG("ERROR: SplitTree is empty");

        return;

    }

    

    TerminalPanel* targetPanel = sourcePanel;

    

    if (targetPanel) {

        SSH_LOG("HandleSplit: using sourcePanel from callback=" << targetPanel);

    } else {

        // Fallback: find first leaf

        std::function<SplitNode*(SplitNode*)> findFirstLeaf = [&](SplitNode* node) -> SplitNode* {

            if (!node) return nullptr;

            if (node->type == SplitNodeType::Leaf) return node;

            SplitNode* found = findFirstLeaf(node->left.get());

            if (found) return found;

            return findFirstLeaf(node->right.get());

        };

        SplitNode* firstLeaf = findFirstLeaf(tree->GetRoot());

        if (firstLeaf) {

            targetPanel = dynamic_cast<TerminalPanel*>(firstLeaf->content.get());

            SSH_LOG("HandleSplit: fallback to first leaf panel=" << targetPanel);

        }

    }

    

    if (targetPanel) {

        SSH_LOG("Splitting target panel using SplitManager");

        m_splitManager->Split(targetPanel, mode);

    } else {

        SSH_LOG("ERROR: Could not find target panel to split");

    }

}



void ConnectInfo::SetTabLabel(const wxString& label) {
    if (m_label) {
        m_label->SetLabel(label);
        m_cachedWidth = 0;
        Layout();
        Refresh();
    }
    // Keep the notebook page text in sync, and ask the title bar to
    // re-layout so the tab width adapts to the new label.
    wxWindow* current = GetParent();
    while (current) {
        wxSimplebook* notebook = dynamic_cast<wxSimplebook*>(current);
        if (notebook) {
            if (m_contentPanel) {
                for (size_t i = 0; i < notebook->GetPageCount(); ++i) {
                    if (notebook->GetPage(i) == m_contentPanel) {
                        notebook->SetPageText(i, label);
                        break;
                    }
                }
            }
            break;
        }
        current = current->GetParent();
    }
    current = GetParent();
    while (current) {
        CustomTitleBar* titleBar = dynamic_cast<CustomTitleBar*>(current);
        if (titleBar) {
            titleBar->RelayoutTabs();
            break;
        }
        current = current->GetParent();
    }
}

void ConnectInfo::SwitchToSSH(const DeviceConfig& deviceConfig) {
    SSH_LOG("ConnectInfo::SwitchToSSH called");
    m_isLocalTerminal = false;
    m_terminalThread = nullptr;
    m_deviceConfig = deviceConfig;

    // Rename the tab to username@address
    wxString label;
    if (!deviceConfig.username.empty() && !deviceConfig.address.empty()) {
        label = wxString::FromUTF8(deviceConfig.username) + "@" + wxString::FromUTF8(deviceConfig.address);
    } else if (!deviceConfig.name.empty()) {
        label = wxString::FromUTF8(deviceConfig.name);
    }
    if (!label.empty()) {
        SetTabLabel(label);
    }

    // Refresh the tab layout
    Layout();
}



ConnectInfo::~ConnectInfo() {

    // Clear raw pointers to prevent use-after-free during member destruction
    // These are owned by wxWidgets and will be destroyed automatically
    // Do NOT call any methods on them as they may already be deleted
    m_termCanvas = nullptr;
    m_contentPanel = nullptr;
    m_label = nullptr;
    m_closeButton = nullptr;
    m_terminalThread = nullptr;

}
