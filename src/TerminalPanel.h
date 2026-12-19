#ifndef TERMINAL_PANEL_H
#define TERMINAL_PANEL_H

#include <wx/wx.h>
#include <wx/splitter.h>
#include <wx/timer.h>
#include <chrono>
#include "ITerminalContainer.h"
#include "LocalTerminalContainer.h"
#include "TermGLCanvas.h"
#include "EventProxy.h"
#include "ISplitable.h"
#include "CommandInterceptor.h"

class InfiniteSplitter;

class TerminalPanel : public wxPanel, public ISplitable {
public:
    TerminalPanel(wxWindow* parent, std::unique_ptr<ITerminalContainer> container = nullptr);
    ~TerminalPanel();
    
    // ISplitable interface implementation
    wxWindow* GetWindow() override { return this; }
    void Shutdown() override;
    bool CanSplit() const override { return HasTerminal(); }
    
    ITerminalContainer* GetTerminalContainer() const { return m_terminalContainer.get(); }
    void SetTerminalContainer(std::unique_ptr<ITerminalContainer> container);
    
    TermGLCanvas* GetCanvas() const { return m_canvas; }
    void SetCanvas(TermGLCanvas* canvas);
    
    void ShowContextMenu();
    bool HasTerminal() const { return m_terminalContainer != nullptr; }
    
    // Called when this panel becomes the active rendering target
    void Activate();
    // Called when this panel is no longer the active rendering target
    void Deactivate();
    
    // Public split interface
    void DoSplit(wxSplitMode mode);
    
    // Get EventProxy for canvas communication
    EventProxyPtr GetEventProxy() const { return m_eventProxy; }

    // Setup canvas connection (public for SplitManager)
    void SetupCanvasConnection();

    // File transfer request handler
    void OnFileTransferRequest(wxCommandEvent& event);

    // Input buffer for command interception
    void AppendToInputBuffer(const std::string& text);
    void ClearInputBuffer();
    const std::string& GetInputBuffer() const { return m_inputBuffer; }
    bool IsLocalTerminal() const;
    bool IsSessionAlive() const;
    void RestartAsLocalTerminal();

    // Command interceptor for local terminals
    CommandInterceptor& GetCommandInterceptor() { return m_commandInterceptor; }
    bool CheckAndHandleLocalCommand();

    // Convert local terminal to SSH terminal
    void ConvertToSSH(const DeviceConfig& device);

    // Update canvas from terminal (public for event-driven callbacks)
    void UpdateCanvasFromTerminal();

private:
    void OnClosePanel(wxCommandEvent& event);
    void OnSize(wxSizeEvent& event);
    void OnKeyDown(wxKeyEvent& event);
    void UpdateCanvasFromTerminalNow();
    void OnCanvasUpdateTimer(wxTimerEvent& event);

    std::unique_ptr<ITerminalContainer> m_terminalContainer;
    TermGLCanvas* m_canvas;
    wxStaticText* m_text;
    EventProxyPtr m_eventProxy;
    int m_prevRows = 0;
    int m_prevCols = 0;

    // Canvas update throttle: coalesce bursts of damage events into ~30fps
    std::chrono::steady_clock::time_point m_lastCanvasUpdate{};
    bool m_canvasUpdatePending = false;
    wxTimer m_canvasUpdateTimer;
    static const int CANVAS_UPDATE_TIMER_ID = 30001;

    // Input buffer for command interception
    std::string m_inputBuffer;
    CommandInterceptor m_commandInterceptor;
};

#endif
