#include "AppWindow.h"
#include "GlobalConfig.h"
#include "TranslationHelper.h"
#ifdef OTERM_APPLE_IAP
#include "IapPurchase.h"
#endif
#include <iostream>
#include <openssl/rand.h>
#include <wx/simplebook.h>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif
#include "ConnectionDialog.h"
#include "AsynchronousSFTPTask.h"
#ifdef __APPLE__
#include "MacFolderAccess.h"
#endif
#include "DeviceConfig.h"
#include "AccountPanel.h"
#include "sync/SyncEngine.h"
#include "sync/SyncState.h"
#include "TermGLCanvas.h"
#include "DeviceListPanel.h"
#include "UiColors.h"
#include "SSHManager.h"
#include <wx/stdpaths.h>
#include <wx/filename.h>
#include <filesystem>
#include <chrono>
#include <random>
#include <iomanip>
#include <sstream>
#include <fstream>
#include "ConnectInfo.h"
#include "UrlScheme.h"

#ifndef _WIN32
#include <sys/wait.h>
#include <signal.h>

// Global SIGCHLD handler to reap zombie child processes
void sigchld_handler(int sig) {
    int status;
    pid_t pid;
    // Reap all zombie child processes
    while ((pid = waitpid(-1, &status, WNOHANG)) > 0) {
        // Child process reaped, no action needed
    }
}
#endif

int AppWindow::s_globalTabCounter = 0;
#include "TerminalPanel.h"
#include "InfiniteSplitter.h"
#include "LocalTerminalContainer.h"
#include "VTermManager.h"

#if defined(__WXMSW__)
#include <wx/msw/private.h>
#include <Windows.h>
#endif

#if defined(__WXMAC__)
#include "MacTitleBar.h"
#include <wx/osx/core/cfstring.h>
#endif

// Custom logger that writes to both stderr and a fixed log file
class wxLogFileAndStderr : public wxLog {
public:
    wxLogFileAndStderr(const std::string& path) : m_path(path) {
        std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    }
protected:
    virtual void DoLogText(const wxString& msg) override {
        wxLogStderr* stderrLog = new wxLogStderr();
        stderrLog->LogText(msg);
        delete stderrLog;
        std::ofstream f(m_path, std::ios::app);
        if (f.is_open()) {
            auto now = std::chrono::system_clock::now();
            auto t = std::chrono::system_clock::to_time_t(now);
            std::tm tm;
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            f << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << " [wxLog] " << msg.ToStdString() << std::endl;
        }
    }
private:
    std::string m_path;
};

static void CustomAssertHandler(const wxString& file, int line, const wxString& func,
                                const wxString& cond, const wxString& msg) {
    // std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    // if (f.is_open()) {
    //     auto now = std::chrono::system_clock::now();
    //     auto t = std::chrono::system_clock::to_time_t(now);
    //     std::tm tm;
    // #ifdef _WIN32
    //     localtime_s(&tm, &t);
    // #else
    //     localtime_r(&t, &tm);
    // #endif
    //     f << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << " [ASSERT] ";
    //     f << "File: " << file.ToStdString() << ":" << line;
    //     if (!func.IsEmpty()) f << " Func: " << func.ToStdString();
    //     if (!cond.IsEmpty()) f << " Condition: " << cond.ToStdString();
    //     if (!msg.IsEmpty()) f << " Message: " << msg.ToStdString();
    //     f << std::endl;
    // }
    // Also write to stderr so it shows up in console if attached
    std::cerr << "ASSERT in " << file.ToStdString() << ":" << line;
    if (!cond.IsEmpty()) std::cerr << " condition '" << cond.ToStdString() << "'";
    if (!msg.IsEmpty()) std::cerr << " message '" << msg.ToStdString() << "'";
    std::cerr << std::endl;
}

class MyApp : public wxApp {
public:
    virtual bool OnInit() override;
    virtual int OnRun() override;
    virtual int OnExit() override;
    virtual void OnAssertFailure(const wxChar* file, int line, const wxChar* func,
                                 const wxChar* cond, const wxChar* msg) override;
#ifdef __WXMAC__
    virtual void MacOpenURL(const wxString& url) override;
#endif
};

#ifdef __WXMAC__
void MyApp::MacOpenURL(const wxString& url) {
    if (url.StartsWith("oterm://")) UrlScheme::Activate();
}
#endif

wxIMPLEMENT_APP(MyApp);

void MyApp::OnAssertFailure(const wxChar* file, int line, const wxChar* func,
                            const wxChar* cond, const wxChar* msg) {
    // std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    // if (f.is_open()) {
    //     auto now = std::chrono::system_clock::now();
    //     auto t = std::chrono::system_clock::to_time_t(now);
    //     std::tm tm;
    // #ifdef _WIN32
    //     localtime_s(&tm, &t);
    // #else
    //     localtime_r(&t, &tm);
    // #endif
    //     f << std::put_time(&tm, "%Y-%m-%d %H:%M:%S") << " [ASSERT] ";
    //     if (file) f << "File: " << wxString(file).ToStdString() << ":" << line;
    //     if (func && wxString(func).Len() > 0) f << " Func: " << wxString(func).ToStdString();
    //     if (cond && wxString(cond).Len() > 0) f << " Condition: " << wxString(cond).ToStdString();
    //     if (msg && wxString(msg).Len() > 0) f << " Message: " << wxString(msg).ToStdString();
    //     f << std::endl;
    // }
    std::cerr << "ASSERT in " << (file ? wxString(file).ToStdString() : "?") << ":" << line;
    if (cond) std::cerr << " condition '" << wxString(cond).ToStdString() << "'";
    if (msg) std::cerr << " message '" << wxString(msg).ToStdString() << "'";
    std::cerr << std::endl;
}

bool MyApp::OnInit() {
    // std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    // if (f.is_open()) f << "[APP] MyApp::OnInit called" << std::endl;

    // Remove scrollback cache files left behind by previous runs.
    VTermManager::CleanupStaleScrollbackFiles();

    // Register the oterm:// scheme (no-op on macOS) and exit immediately
    // when this process is a second copy launched just to deliver a URL.
    UrlScheme::Register();
    if (UrlScheme::ForwardIfUrl(argc, argv)) return false;

    try {
#ifdef __WXMSW__
        // Enable Per-Monitor v2 DPI awareness before creating any windows
        // This tells Windows not to lie about DPI and to report the true physical size
        // Using Windows API directly since wxWidgets SetDpiAwareness may not be available
        typedef HRESULT (WINAPI *SetProcessDpiAwarenessContext_t)(DPI_AWARENESS_CONTEXT);
        HMODULE user32 = GetModuleHandleW(L"user32.dll");
        if (user32) {
            SetProcessDpiAwarenessContext_t pSetProcessDpiAwarenessContext =
                (SetProcessDpiAwarenessContext_t)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
            if (pSetProcessDpiAwarenessContext) {
                pSetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
            }
        }

#endif

#if ENABLE_SSH_LOG
        wxLog::SetActiveTarget(new wxLogFileAndStderr((std::filesystem::temp_directory_path() / "oterm_wx.log").string()));
#endif

#if defined(__WXMAC__)
        // Activate as early as possible — before the master-password dialog.
        // A bundled app launched via Finder may not be frontmost/activated,
        // and any window shown before activation can end up ordered out on
        // an invisible space (modal dialog => app looks dead).
        MacActivateApp();
#endif

#ifndef _WIN32
        // Register SIGCHLD handler to reap zombie child processes
        struct sigaction sa;
        sa.sa_handler = sigchld_handler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_NOCLDSTOP | SA_RESTART;
        sigaction(SIGCHLD, &sa, nullptr);
#endif

        // Set application name for proper config directory
        wxApp::SetAppName("OceanTerm");
        wxApp::SetVendorName("OceanTerm");

        // Initialize global config from command line arguments
        GlobalConfig::InitializeFromCommandLine(argc, argv);

        TranslationHelper::Load(wxString::FromUTF8(GlobalConfig::GetLanguage().c_str()));
#ifdef __APPLE__
        const std::string folderErrors = MacFolderAccess::Restore(GlobalConfig::GetConfigPath());
        if (!folderErrors.empty()) {
            wxMessageBox(TranslationHelper::Tr("folderRestoreFailed") + "\n" +
                         wxString::FromUTF8(folderErrors.c_str()),
                         TranslationHelper::Tr("error"), wxOK | wxICON_WARNING);
        }
#endif



        // Master password is managed automatically via Keychain/DPAPI — no user
        // prompt. On first launch a random key is generated and stored.
        // If the store exists but can't be read (e.g. access denied), run
        // without a key instead of generating a new one, which would orphan
        // everything already saved.
        const bool credentialStoreReady = DeviceConfig::IsCredentialStoreAvailable();
        std::string masterPassword = DeviceConfig::LoadCredential("master.password");
        if (masterPassword.empty() && credentialStoreReady) {
            // Generate a random 32-byte hex key
            static const char* hex = "0123456789abcdef";
            unsigned char bytes[32];
            if (RAND_bytes(bytes, sizeof(bytes)) != 1) {
                std::random_device rd;
                for (auto& b : bytes) b = static_cast<unsigned char>(rd());
            }
            masterPassword.reserve(64);
            for (unsigned char b : bytes) {
                masterPassword += hex[b >> 4];
                masterPassword += hex[b & 0xF];
            }
            if (!DeviceConfig::StoreCredential("master.password", masterPassword)) {
                masterPassword.clear();
            }
        }
        GlobalConfig::SetActiveMasterPassword(masterPassword);

        if (masterPassword.empty()) {
            // Credential store unavailable: leave settings.json untouched
        } else if (!GlobalConfig::HasMasterPassword()) {
            // First run: record the key hash and system defaults
            GlobalConfig::SetMasterPassword(masterPassword);

            GlobalConfig::SetFontName("");
            GlobalConfig::SetFontSize(0);
            GlobalConfig::SaveSettings();
        } else if (!GlobalConfig::VerifyMasterPassword(masterPassword)) {
            // Keep settings.json hash synchronized with the vault-stored master password
            GlobalConfig::SetMasterPassword(masterPassword);
            GlobalConfig::SaveSettings();
        }

#ifdef OTERM_APPLE_IAP
        Iap::Initialize();
#endif
        // Config sync: load local state and kick the background engine.
        // Remote-merged devices surface through the existing update event.
        SyncState::Instance().Load();
        if (SyncState::Instance().Enabled()) {
            SyncEngine::Instance().OnDevicesChanged = []() {
                if (wxTheApp && wxTheApp->GetTopWindow()) {
                    wxQueueEvent(wxTheApp->GetTopWindow(),
                                 new wxCommandEvent(wxEVT_DEVICE_LIST_UPDATE));
                }
            };
            SyncEngine::Instance().RequestSync();
        }

        // Initialize SSH log file early if logging is enabled
#if ENABLE_SSH_LOG
        try {
            std::filesystem::path log_dir = std::filesystem::path(GlobalConfig::GetLogPath());
            std::filesystem::create_directories(log_dir);

            auto now = std::chrono::system_clock::now();
            auto t = std::chrono::system_clock::to_time_t(now);
            std::tm tm;
#ifdef _WIN32
            localtime_s(&tm, &t);
#else
            localtime_r(&t, &tm);
#endif
            std::ostringstream filename;
            filename << "ssh_" << std::put_time(&tm, "%Y%m%d_%H%M%S") << ".log";

            std::filesystem::path log_path = log_dir / filename.str();
            ssh_log_file.open(log_path, std::ios::out | std::ios::app);

            if (ssh_log_file.is_open()) {
                ssh_log_initialized = true;
                ssh_log_file << "=== SSH Log Session Started ===" << std::endl;
                ssh_log_file.flush();
                SSH_LOG("Application starting");
            }
        } catch (const std::exception& e) {
            // If log initialization fails, silently continue without logging
        }
#endif

        // Get DPI scale factor after enabling DPI awareness and store globally
        double dpiScale = 1.0;
#ifdef __WXMSW__
        HDC hdc = GetDC(nullptr);
        if (hdc) {
            dpiScale = static_cast<double>(GetDeviceCaps(hdc, LOGPIXELSX)) / 96.0;
            ReleaseDC(nullptr, hdc);
        }
#endif
        GlobalConfig::SetDPIScaleFactor(dpiScale);

        // Adjust initial window size by DPI scale factor
        wxSize initialSize(800, 600);
        initialSize.SetWidth(static_cast<int>(initialSize.GetWidth() * dpiScale));
        initialSize.SetHeight(static_cast<int>(initialSize.GetHeight() * dpiScale));

        AppWindow* frame = new AppWindow("OceanTerm", wxPoint(50, 50), initialSize);
#ifdef __WXGTK__
        // wxGTK realizes the window before its first allocation. GTK needs
        // the real dimensions to calculate client-side shadow/resize regions.
        GtkAllocation allocation{0, 0, initialSize.x, initialSize.y};
        gtk_widget_size_allocate(frame->GetHandle(), &allocation);
#endif
        frame->Show(true);
        frame->Raise();
        RestoreAccountSession();
        UrlScheme::Listen(frame);
        SSH_LOG("Main window created and shown with DPI scale: " << dpiScale << ", size: " << initialSize.GetWidth() << "x" << initialSize.GetHeight());
        return true;
    } catch (const std::exception& e) {
        std::cerr << "Exception in OnInit: " << e.what() << std::endl;
        return false;
    }
}

int MyApp::OnRun() {
    SSH_LOG("MyApp::OnRun called - entering main loop");
    int result = wxApp::OnRun();
    SSH_LOG("MyApp::OnRun exited with result: " << result);
    return result;
}

int MyApp::OnExit() {
#ifdef OTERM_APPLE_IAP
    Iap::Shutdown();
#endif
#ifdef __APPLE__
    AsynchronousSFTPTask::CleanAllActiveTasks();
    MacFolderAccess::Shutdown();
#endif
    return wxApp::OnExit();
}


wxDEFINE_EVENT(wxEVT_SSH_DIRECT_CONNECT, wxCommandEvent);
wxDEFINE_EVENT(wxEVT_DEVICE_SHOW_REQUEST, wxCommandEvent);
wxDEFINE_EVENT(wxEVT_CREATE_LOCAL_TAB, wxCommandEvent);

wxBEGIN_EVENT_TABLE(AppWindow, wxFrame)
    EVT_MENU(wxID_EXIT, AppWindow::OnQuit)
    EVT_CLOSE(AppWindow::OnClose)
    EVT_MENU(wxID_NEW, AppWindow::OnNewTab)
    EVT_MENU(ID_NEW_TAB, AppWindow::OnNewLocalTerminal)
    EVT_IDLE(AppWindow::OnIdle)
    EVT_SIZE(AppWindow::OnSize)
    EVT_COMMAND(wxID_ANY, wxEVT_DEVICE_OPEN_REQUEST, AppWindow::OnDeviceOpenRequest)
    EVT_COMMAND(wxID_ANY, wxEVT_DEVICE_DELETE_REQUEST, AppWindow::OnDeviceDeleteRequest)
    EVT_COMMAND(wxID_ANY, wxEVT_DEVICE_LIST_UPDATE, AppWindow::OnDeviceListUpdate)
    EVT_COMMAND(wxID_ANY, wxEVT_SSH_DIRECT_CONNECT, AppWindow::OnSSHDirectConnect)
    EVT_COMMAND(wxID_ANY, wxEVT_DEVICE_SHOW_REQUEST, AppWindow::OnDeviceShowRequest)
    EVT_MENU(wxID_ANY, AppWindow::OnFileTransferRequest)
    EVT_COMMAND(wxID_ANY, wxEVT_CREATE_LOCAL_TAB, AppWindow::OnCreateLocalTab)
    EVT_TIMER(wxID_ANY, AppWindow::OnDeviceShowTimer)
wxEND_EVENT_TABLE()

AppWindow::AppWindow(const wxString& title, const wxPoint& pos, const wxSize& size)
#ifdef __WXMSW__
    : wxFrame(nullptr, wxID_ANY, title, pos, size, wxCLIP_CHILDREN | wxRESIZE_BORDER | wxMAXIMIZE_BOX | wxMINIMIZE_BOX)
#else
    // Keep native window management on Cocoa and GTK.
    : wxFrame(nullptr, wxID_ANY, title, pos, size, wxDEFAULT_FRAME_STYLE)
#endif
{
#ifdef __WXGTK__
    // Opt into GTK client-side borders, but don't reserve the theme's header
    // height: the wx tab strip already contains all window controls.
    auto* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_no_show_all(header, TRUE);
    gtk_window_set_titlebar(GTK_WINDOW(GetHandle()), header);
    gtk_widget_hide(header);
    // wxGTK sets the frame decoration hints during realization. Keep the
    // window manager from adding a second title bar on X11/XWayland.
    g_signal_connect_after(GetHandle(), "map", G_CALLBACK(+[](GtkWidget* frame, gpointer) {
        gdk_window_set_decorations(gtk_widget_get_window(frame), static_cast<GdkWMDecoration>(0));
    }), nullptr);
#endif
    m_deviceShowTimer.SetOwner(this);
    m_pendingDeviceShowPanel = nullptr;

    // std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    // if (f.is_open()) f << "[APPWINDOW] AppWindow constructor called" << std::endl;

    // Initialize locale to fix encoding issues
    static wxLocale locale;
    locale.Init();
    
    // Load translations using TranslationHelper
    std::string lang = GlobalConfig::GetLanguage();
    TranslationHelper::Load(wxString::FromUTF8(lang.c_str()));

#ifndef __WXMSW__
    SetDoubleBuffered(true);
#endif
    const wxColour chromeBg = CurrentUiPalette().bgWindow;
    ApplyDarkTitleBar(this);
    SetBackgroundColour(chromeBg);
    this->SetThemeEnabled(false);
    m_notebook = new wxSimplebook(this, wxID_ANY);
    m_notebook->SetBackgroundColour(chromeBg);
    m_notebook->Bind(wxEVT_BOOKCTRL_PAGE_CHANGED, [this](wxBookCtrlEvent& event) {
        event.Skip();
        TermGLCanvas::SyncBookVisibility(m_notebook);
    });

    // Re-theme chrome when the OS appearance switches at runtime.
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        event.Skip();
        m_appWasDark = SystemUsesDarkTheme();
        RethemeChrome();
    });

    // wxMSW does not reliably deliver wxEVT_SYS_COLOUR_CHANGED for dark-mode
    // toggles, so also poll the effective appearance and re-theme on change.
    m_appWasDark = SystemUsesDarkTheme();
    m_appearanceTimer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        const bool dark = SystemUsesDarkTheme();
        if (dark != m_appWasDark) {
            m_appWasDark = dark;
            RethemeChrome();
        }
    }, m_appearanceTimer.GetId());
    m_appearanceTimer.Start(2000);

    m_syncTimer.SetOwner(this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        auto& st = SyncState::Instance();
        if (st.Joined() && st.Enabled())
            SyncEngine::Instance().RequestSync();
    }, m_syncTimer.GetId());
    m_syncTimer.Start(10 * 60 * 1000);

    m_titleBar = new CustomTitleBar(this, m_notebook, this);

    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
#ifndef __WXMAC__
    sizer->Add(m_titleBar, 0, wxEXPAND | wxTOP | wxLEFT | wxRIGHT, 2);
    sizer->Add(m_notebook, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 3);
#else
    sizer->Add(m_titleBar, 0, wxEXPAND);
    sizer->Add(m_notebook, 1, wxEXPAND);
#endif

    SetSizer(sizer);

    Layout();

    // Set focus to enable keyboard input
    SetFocus();

    // CreateLocalTerminalTab directly instead of starting with a homepage dashboard
    CreateLocalTerminalTab();

    Centre();

#ifdef __WXMSW__
    ::SetWindowPos(GetHWND(), NULL, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
#endif

#if defined(__WXMAC__)
    // macOS: Extend content area to title bar for native tab bar appearance
    // Delay until after window is shown
    CallAfter([this]() {
        SetupMacTitleBar(GetHandle());
        // Bring the window forward — when the app is launched while another
        // app owns a fullscreen space, the new window can end up ordered out
        // on the desktop space without this.
        MacWindowMoveToActiveSpace(GetHandle());
        MacActivateApp();
        Raise();
    });
#endif
}

AppWindow::~AppWindow() {
    // Don't close m_uv_loop - it's shared context for all sockets
    // The loop will be cleaned up when the application exits
}

void AppWindow::CreateDashboardTab() {
    // Create device list panel
    DeviceListPanel* deviceListPanel = new DeviceListPanel(m_notebook);

    // Add tab with device list
    DeviceConfig emptyConfig;
    ConnectInfo* homeTab = m_titleBar->AddTab(TranslationHelper::Tr("home"), deviceListPanel, emptyConfig, false, false);
}

void AppWindow::RethemeChrome() {
    if (m_retheming) return;
    m_retheming = true;

    const UiPalette pal = CurrentUiPalette();
    ApplyDarkTitleBar(this);
    SetBackgroundColour(pal.bgWindow);
    if (m_notebook) m_notebook->SetBackgroundColour(pal.bgWindow);
    if (m_titleBar) m_titleBar->ApplyPaletteColours();
    // Repaint the whole subtree: widgets that query the palette at paint time
    // (title bar, tab strip) pick up the new colours immediately. Panels that
    // cache colours (DeviceListPanel, FileTransferDialog) re-theme themselves
    // via their own appearance polls — do not reach into children here.
    std::function<void(wxWindow*)> repaint = [&](wxWindow* w) {
        if (w->IsBeingDeleted()) return;
        w->Refresh();
        const wxWindowList children = w->GetChildren();
        for (wxWindow* child : children) repaint(child);
    };
    repaint(this);

    m_retheming = false;
}

void AppWindow::CreateTerminalTab(const DeviceConfig& device) {
    SSH_LOG("AppWindow::CreateTerminalTab called");
    DeviceConfig newDevice = device;
    SSH_LOG("Device selected: " << newDevice.name);

    // Create TerminalPanel without LocalTerminalContainer (will use SSH thread)
    TerminalPanel* terminalPanel = new TerminalPanel(m_notebook, nullptr);
    
    // Create TermGLCanvas and set it to the panel
    TermGLCanvas* terminalCanvas = new TermGLCanvas(terminalPanel, false);
    terminalPanel->SetCanvas(terminalCanvas);
    
    // Tab label defaults to username@address; fall back to generic name
    wxString tabLabel;
    if (!newDevice.username.empty() && !newDevice.address.empty()) {
        tabLabel = wxString::FromUTF8(newDevice.username) + "@" + wxString::FromUTF8(newDevice.address);
    } else if (!newDevice.name.empty()) {
        tabLabel = wxString::FromUTF8(newDevice.name);
    } else {
        tabLabel = wxString::Format("%s%d", TranslationHelper::Tr("tab"), ++s_globalTabCounter);
    }
    ConnectInfo* newTab = m_titleBar->AddTab(tabLabel, terminalPanel, newDevice);
    SSH_LOG("Tab added to title bar");

    // Connect to SSH
    if (newTab) {
        SSH_LOG("Calling Connect() on tab");
        newTab->Connect();
        SSH_LOG("Connect() returned");

        // Show IME input box by triggering tab selection
        terminalCanvas->ShowIMEInputBox();
        SSH_LOG("IME input box shown for new tab");
    }
}

void AppWindow::CreateLocalTerminalTab() {
    // {
    //     std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    //     if (f.is_open()) f << "[APP] CreateLocalTerminalTab entered" << std::endl;
    // }

    // Create TerminalPanel with LocalTerminalContainer
    auto container = std::make_unique<LocalTerminalContainer>(24, 120, "");
    // {
    //     std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    //     if (f.is_open()) f << "[APP] LocalTerminalContainer created, thread=" << (container->GetThread() ? "yes" : "no") << std::endl;
    // }
    
    TerminalPanel* terminalPanel = new TerminalPanel(m_notebook, std::move(container));
    // {
    //     std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    //     if (f.is_open()) f << "[APP] TerminalPanel created, IsLocalTerminal=" << terminalPanel->IsLocalTerminal() << std::endl;
    // }
    
    // Create TermGLCanvas and set it to the panel
    TermGLCanvas* terminalCanvas = new TermGLCanvas(terminalPanel, false);
    terminalPanel->SetCanvas(terminalCanvas);
    // {
    //     std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    //     if (f.is_open()) f << "[APP] TermGLCanvas created and set" << std::endl;
    // }
    
    // Note: key callback is set by TerminalPanel::SetCanvas -> SetupCanvasConnection
    
    DeviceConfig emptyConfig;
    wxString tabLabel = wxString::Format("%s%d", TranslationHelper::Tr("tab"), ++s_globalTabCounter);
    ConnectInfo* newTab = m_titleBar->AddTab(tabLabel, terminalPanel, emptyConfig, true, true);

    // {
    //     std::ofstream f((std::filesystem::temp_directory_path() / "oterm_alert.log").string(), std::ios::app);
    //     if (f.is_open()) f << "[APP] AddTab returned newTab=" << (newTab ? "yes" : "no") << std::endl;
    // }

    if (newTab) {
        SSH_LOG("Calling Connect() on tab");
        newTab->Connect();
        SSH_LOG("Connect() returned");
        CallAfter([terminalCanvas]() {
            if (terminalCanvas) {
                terminalCanvas->SetFocus();
                terminalCanvas->ShowIMEInputBox();
            }
        });
    } else {
        SSH_LOG("ERROR: newTab is null");
    }
}

void AppWindow::OnQuit(wxCommandEvent& WXUNUSED(event)) {
    Close(true);
}

void AppWindow::OnClose(wxCloseEvent& event) {
    auto startTime = std::chrono::steady_clock::now();
    SSH_LOG("AppWindow::OnClose called");
    
    // Stop all terminal threads before closing
    // Iterate through all tabs and stop their threads
    if (m_notebook) {
        auto notebookTime = std::chrono::steady_clock::now();
        SSH_LOG("Found notebook with " << m_notebook->GetPageCount() << " pages");
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i) {
            auto pageTime = std::chrono::steady_clock::now();
            wxWindow* page = m_notebook->GetPage(i);
            if (page) {
                SSH_LOG("Processing page " << i);
                // Try to find TermGLCanvas and stop its threads
                TermGLCanvas* canvas = dynamic_cast<TermGLCanvas*>(page);
                if (!canvas) {
                    // Check if it's a TerminalPanel
                    TerminalPanel* panel = dynamic_cast<TerminalPanel*>(page);
                    if (panel) {
                        canvas = panel->GetCanvas();
                        SSH_LOG("Found TerminalPanel, canvas=" << canvas);
                    }
                }
                if (!canvas) {
                    // Check if it's an InfiniteSplitter
                    InfiniteSplitter* splitter = dynamic_cast<InfiniteSplitter*>(page);
                    if (splitter) {
                        SSH_LOG("Found InfiniteSplitter");
                        wxWindow* window1 = splitter->GetWindow1();
                        if (window1) {
                            TerminalPanel* panel = dynamic_cast<TerminalPanel*>(window1);
                            if (panel) canvas = panel->GetCanvas();
                        }
                        if (!canvas && splitter->GetWindow2()) {
                            wxWindow* window2 = splitter->GetWindow2();
                            if (window2) {
                                TerminalPanel* panel = dynamic_cast<TerminalPanel*>(window2);
                                if (panel) canvas = panel->GetCanvas();
                            }
                        }
                    }
                }
                
                if (canvas) {
                    auto stopTime = std::chrono::steady_clock::now();
                    SSH_LOG("Stopping threads for canvas at page " << i);
                    canvas->StopThreads();
                    auto stopDuration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - stopTime).count();
                    SSH_LOG("StopThreads took " << stopDuration << "ms for page " << i);
                } else {
                    SSH_LOG("No canvas found for page " << i);
                }
            }
            auto pageDuration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - pageTime).count();
            SSH_LOG("Page " << i << " processing took " << pageDuration << "ms");
        }
        auto notebookDuration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - notebookTime).count();
        SSH_LOG("Notebook processing took " << notebookDuration << "ms");
    }
    
    SSH_LOG("All threads stopped, proceeding with close");
    SyncEngine::Instance().Flush();
    SyncEngine::Instance().Shutdown();
    event.Skip();
    // Ensure the whole program exits when the window's close button is
    // clicked (don't linger as a background/dock process).
    wxExit();
    auto totalDuration = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime).count();
    SSH_LOG("AppWindow::OnClose completed, total time: " << totalDuration << "ms");
}

void AppWindow::OnNewTab(wxCommandEvent& WXUNUSED(event)) {
    SSH_LOG("AppWindow::OnNewTab called");
    ConnectionDialog dialog(this, TranslationHelper::Tr("deviceList"));
    if (dialog.ShowModal() == wxID_OK) {
        DeviceConfig newDevice = dialog.GetSelectedDevice();
        SSH_LOG("Device selected: " << newDevice.name);
        CreateTerminalTab(newDevice);
    }
}

void AppWindow::OnNewLocalTerminal(wxCommandEvent& WXUNUSED(event)) {
    SSH_LOG("AppWindow::OnNewLocalTerminal called");
    CreateLocalTerminalTab();
}

void AppWindow::OnSSHDirectConnect(wxCommandEvent& event) {
    SSH_LOG("AppWindow::OnSSHDirectConnect called");
    TerminalPanel* panel = (TerminalPanel*)event.GetEventObject();
    if (!panel) {
        SSH_LOG("OnSSHDirectConnect: panel is null");
        return;
    }
    
    wxString cmd = event.GetString();
    std::string cmdStr = cmd.ToStdString();
    SSH_LOG("SSH direct connect command: " << cmdStr);

    // Parse "oc ssh [user@]address[:port]"
    // Remove "oc ssh" prefix
    std::string target = cmdStr;
    size_t sshPos = target.find("oc ssh");
    if (sshPos == 0) {
        target = target.substr(7); // skip "oc ssh"
    }
    // Trim whitespace
    size_t start = target.find_first_not_of(" \t");
    if (start == std::string::npos) {
        SSH_LOG("No target specified after oc ssh");
        return;
    }
    target = target.substr(start);

    // Extract port if present (address:port)
    std::string port = "22";
    size_t colonPos = target.rfind(':');
    if (colonPos != std::string::npos) {
        port = target.substr(colonPos + 1);
        target = target.substr(0, colonPos);
    }

    // Extract username if present (user@address)
    std::string username = "root";
    std::string address = target;
    size_t atPos = target.find('@');
    if (atPos != std::string::npos) {
        username = target.substr(0, atPos);
        address = target.substr(atPos + 1);
    }

    SSH_LOG("Parsed SSH: username=" << username << ", address=" << address << ", port=" << port);

    // Validate that we have an address
    if (address.empty()) {
        SSH_LOG("No address specified for SSH connection");
        // Don't return, just log and continue - the SSH connection will fail gracefully
        // This allows the terminal to remain functional
        return;
    }

    DeviceConfig device;
    device.id = "direct_" + username + "@" + address;
    device.name = username + "@" + address;
    device.username = username;
    device.address = address;
    device.port = port;
    device.auth_method = "password";

    // Convert the current local terminal panel to SSH
    panel->ConvertToSSH(device);
    
    // Find the ConnectInfo for this panel and switch it to SSH
    if (m_titleBar) {
        for (auto* tab : m_titleBar->GetTabs()) {
            if (tab->GetContentPanel() == panel) {
                tab->SwitchToSSH(device);
                m_titleBar->RelayoutTabs();
                break;
            }
        }
    }
}

void AppWindow::OnDeviceShowTimer(wxTimerEvent& event) {
    if (!m_pendingDeviceShowPanel) return;
    
    TerminalPanel* panel = m_pendingDeviceShowPanel;
    m_pendingDeviceShowPanel = nullptr;
    
    ConnectionDialog dialog(this, TranslationHelper::Tr("deviceList"));
    if (dialog.ShowModal() == wxID_OK) {
        DeviceConfig newDevice = dialog.GetSelectedDevice();
        SSH_LOG("Device selected: " << newDevice.name);

        // Convert the current local terminal panel to SSH
        panel->ConvertToSSH(newDevice);

        // Find the ConnectInfo for this panel, update its label and internal thread pointers
        if (m_titleBar) {
            for (auto* tab : m_titleBar->GetTabs()) {
                if (tab->GetContentPanel() == panel) {
                    SSH_LOG("OnDeviceShowRequest: found ConnectInfo tab=" << tab << ", switching to SSH");
                    tab->SwitchToSSH(newDevice);
                    m_titleBar->RelayoutTabs();
                    break;
                }
            }
        }
    } else {
        SSH_LOG("Device selection cancelled");
    }
}

void AppWindow::OnDeviceShowRequest(wxCommandEvent& event) {
    SSH_LOG("AppWindow::OnDeviceShowRequest called");
    TerminalPanel* panel = (TerminalPanel*)event.GetEventObject();
    if (!panel) {
        SSH_LOG("OnDeviceShowRequest: panel is null");
        return;
    }

    // Start the timer to break the event loop nesting issue
    // We use a CallAfter to trigger the timer, just to be absolutely sure
    // we're completely out of the keyboard event processing context
    CallAfter([this, panel]() {
        m_pendingDeviceShowPanel = panel;
        m_deviceShowTimer.StartOnce(50); // 50ms delay
    });
}

void AppWindow::OnFileTransferRequest(wxCommandEvent& event) {
    SSH_LOG("AppWindow::OnFileTransferRequest called, GetInt()=" << event.GetInt());
    if (event.GetInt() == 2) {
        wxWindow* sender = dynamic_cast<wxWindow*>(event.GetEventObject());
        if (sender) {
            // Walk up to find TerminalPanel
            TerminalPanel* panel = nullptr;
            wxWindow* curr = sender;
            while (curr) {
                panel = dynamic_cast<TerminalPanel*>(curr);
                if (panel) break;
                curr = curr->GetParent();
            }
            
            if (panel) {
                SSH_LOG("AppWindow::OnFileTransferRequest: found TerminalPanel=" << panel);
                // Find the top-level notebook page that contains this panel
                wxWindow* page = panel;
                while (page && page->GetParent() != m_notebook) {
                    page = page->GetParent();
                }
                
                if (page && m_notebook && m_titleBar) {
                    int pageIndex = m_notebook->FindPage(page);
                    SSH_LOG("AppWindow::OnFileTransferRequest: found notebook page index=" << pageIndex);
                    if (pageIndex != wxNOT_FOUND && pageIndex < (int)m_titleBar->GetTabs().size()) {
                    for (auto* tab : m_titleBar->GetTabs()) {
                        if (tab && (tab->GetContentPanel() == panel || tab->GetContentPanel() == page)) {
                            SSH_LOG("AppWindow::OnFileTransferRequest: found ConnectInfo=" << tab << ", showing dialog");
                            tab->ShowFileTransferDialog();
                            return;
                        }
                    }
                        ConnectInfo* tab = m_titleBar->GetTabs()[pageIndex];
                        SSH_LOG("AppWindow::OnFileTransferRequest: found ConnectInfo=" << tab << ", showing dialog");
                        tab->ShowFileTransferDialog();
                        return;
                    }
                }
                SSH_LOG("AppWindow::OnFileTransferRequest: ConnectInfo not found for panel=" << panel);
            } else {
                SSH_LOG("AppWindow::OnFileTransferRequest: TerminalPanel not found in sender hierarchy");
            }
        }
    } else {
        event.Skip();
    }
}

void AppWindow::OnCreateLocalTab(wxCommandEvent& event) {
    SSH_LOG("AppWindow::OnCreateLocalTab called");
    CreateLocalTerminalTab();
}

void AppWindow::OnDeviceOpenRequest(wxCommandEvent& event) {
    SSH_LOG("AppWindow::OnDeviceOpenRequest called");
    wxString deviceId = event.GetString();
    std::string deviceIdStr = deviceId.ToStdString();

    std::vector<DeviceConfig> devices = DeviceConfig::LoadFromFile();
    auto it = std::find_if(devices.begin(), devices.end(),
        [&deviceIdStr](const DeviceConfig& device) {
            return device.id == deviceIdStr;
        });

    if (it != devices.end()) {
        SSH_LOG("Opening device with id: " << deviceIdStr << ", name: " << it->name);
        CreateTerminalTab(*it);
    } else {
        SSH_LOG("Device not found with id: " << deviceIdStr);
    }
}

void AppWindow::OnDeviceDeleteRequest(wxCommandEvent& event) {
    SSH_LOG("AppWindow::OnDeviceDeleteRequest called");
    wxString deviceId = event.GetString();
    std::string deviceIdStr = deviceId.ToStdString();

    std::vector<DeviceConfig> devices = DeviceConfig::LoadFromFile();
    auto it = std::find_if(devices.begin(), devices.end(),
        [&deviceIdStr](const DeviceConfig& device) {
            return device.id == deviceIdStr;
        });

    if (it != devices.end()) {
        SSH_LOG("Deleting device with id: " << deviceIdStr << ", name: " << it->name);
        devices.erase(it);
        DeviceConfig::DeleteCredential(deviceIdStr);
        DeviceConfig::SaveToFile(devices);
        SyncState::Instance().MarkDeleted(deviceIdStr, (long)time(nullptr));
        // Refresh device list by finding the DeviceListPanel
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i) {
            wxWindow* page = m_notebook->GetPage(i);
            DeviceListPanel* deviceListPanel = dynamic_cast<DeviceListPanel*>(page);
            if (deviceListPanel) {
                deviceListPanel->DeleteDeviceById(deviceIdStr);
                break;
            }
        }
    } else {
        SSH_LOG("Device not found with id: " << deviceIdStr);
    }
}

void AppWindow::OnDeviceListUpdate(wxCommandEvent& event) {
    SSH_LOG("AppWindow::OnDeviceListUpdate called - refreshing device list");
    // Find the DeviceListPanel and refresh it
    for (size_t i = 0; i < m_notebook->GetPageCount(); ++i) {
        wxWindow* page = m_notebook->GetPage(i);
        DeviceListPanel* deviceListPanel = dynamic_cast<DeviceListPanel*>(page);
        if (deviceListPanel) {
            deviceListPanel->LoadDevices();
            deviceListPanel->RefreshDeviceList();
            break;
        }
    }
}

void AppWindow::OnIdle(wxIdleEvent& event)
{
    static int idle_count = 0;
    idle_count++;
    // No longer need to run libuv loop here - each thread has its own loop
    event.Skip();
}

void AppWindow::OnSize(wxSizeEvent& event) {
    // Force layout recalculation to ensure notebook expands to fill window
    Layout();
    
    // 通知所有tab调整大小
    if (m_titleBar) {
        m_titleBar->NotifyAllTabsResize();
    }
    
    // Log sizes for debugging
    wxSize windowSize = GetClientSize();
    wxSize notebookSize = m_notebook->GetSize();
    
    event.Skip();
}

#if defined(__WXMSW__)
bool AppWindow::MSWHandleMessage(WXLRESULT* result, WXUINT message, WXWPARAM wParam, WXLPARAM lParam) {
    if (message == WM_NCCALCSIZE) {
        // Remove standard frame to use custom title bar
        *result = 0;
        return true;
    }
    else if (message == WM_NCHITTEST) {
        if (!IsMaximized() && !IsFullScreen()) {
            POINT pt;
            pt.x = (short)LOWORD(lParam);
            pt.y = (short)HIWORD(lParam);
            RECT rc;
            if (::GetWindowRect(GetHWND(), &rc)) {
                const int border = static_cast<int>(6 * GlobalConfig::GetDPIScaleFactor());
                const bool left = (pt.x >= rc.left && pt.x < rc.left + border);
                const bool right = (pt.x < rc.right && pt.x >= rc.right - border);
                const bool top = (pt.y >= rc.top && pt.y < rc.top + border);
                const bool bottom = (pt.y < rc.bottom && pt.y >= rc.bottom - border);

                if (top && left) { *result = HTTOPLEFT; return true; }
                if (top && right) { *result = HTTOPRIGHT; return true; }
                if (bottom && left) { *result = HTBOTTOMLEFT; return true; }
                if (bottom && right) { *result = HTBOTTOMRIGHT; return true; }
                if (left) { *result = HTLEFT; return true; }
                if (right) { *result = HTRIGHT; return true; }
                if (top) { *result = HTTOP; return true; }
                if (bottom) { *result = HTBOTTOM; return true; }
            }
        }
    }
    else if (message == WM_GETMINMAXINFO) {
        MINMAXINFO* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        HMONITOR hMonitor = ::MonitorFromWindow(GetHWND(), MONITOR_DEFAULTTONEAREST);
        if (hMonitor) {
            MONITORINFO mi = { sizeof(MONITORINFO) };
            if (::GetMonitorInfo(hMonitor, &mi)) {
                // Set the maximized size and position to the work area (rcWork)
                // This automatically excludes the taskbar!
                mmi->ptMaxSize.x = mi.rcWork.right - mi.rcWork.left;
                mmi->ptMaxSize.y = mi.rcWork.bottom - mi.rcWork.top;
                mmi->ptMaxPosition.x = mi.rcWork.left - mi.rcMonitor.left;
                mmi->ptMaxPosition.y = mi.rcWork.top - mi.rcMonitor.top;
            }
        }
        *result = 0;
        return true;
    }
    return wxFrame::MSWHandleMessage(result, message, wParam, lParam);
}
#endif
