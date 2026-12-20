#pragma once

#include <wx/wx.h>
#include "ConnectInfo.h"
#include <wx/simplebook.h>
#include <vector>

enum {
    ID_SETTINGS = wxID_HIGHEST + 1,
    ID_NEW_TERMINAL,
    ID_UPGRADE,
    ID_HELP,
    ID_OVERFLOW_TAB_BASE
};

class wxSimplebook;

class CustomTitleBar : public wxPanel {
public:
    CustomTitleBar(wxWindow* parent, wxSimplebook* notebook, wxWindow* appWindow = nullptr);
    ConnectInfo* AddTab(const wxString& label, wxWindow* contentPanel, const DeviceConfig& deviceConfig, bool showCloseButton = true, bool isLocalTerminal = false);
    ConnectInfo* GetLastTab();
    void CloseTab(wxWindow* contentPanel);
    void NotifyAllTabsResize();
    int FindNotebookPage(wxWindow* contentPanel) const;
    const std::vector<ConnectInfo*>& GetTabs() const { return m_tabs; }
    void RelayoutTabs() { LayoutTabs(); Refresh(); }
    void HandleTabDragMove(ConnectInfo* draggedTab, const wxPoint& screenPos);
    void HandleTabDragEnd();
    void ApplyPaletteColours();

private:
    void CreateControls();
    void LayoutControls();
    void ToggleMaximize();
    void OnPaint(wxPaintEvent& event);
    void OnEraseBackground(wxEraseEvent& event);
    void OnLeftDown(wxMouseEvent& event);
    void OnLeftUp(wxMouseEvent& event);
    void OnMouseMove(wxMouseEvent& event);
    void OnSize(wxSizeEvent& event);
    void OnClose(wxCommandEvent& event);
    void OnMaximize(wxCommandEvent& event);
    void OnMinimize(wxCommandEvent& event);
    void OnDrawerClicked(wxCommandEvent& event);
    void OnSettings(wxCommandEvent& event);
    void OnNewTerminal(wxCommandEvent& event);
    void OnUpgrade(wxCommandEvent& event);
    void OnHelp(wxCommandEvent& event);
    void OnOverflowTabClicked(wxCommandEvent& event);
    void OnNewTabClicked(wxCommandEvent& event);
    void OnTabClose(wxCommandEvent& event);
    void OnTabSelected(wxCommandEvent& event);

    void OnTabLabelChanged(wxCommandEvent& event);

#ifdef __WXMAC__
    void OnFullScreenEvent(wxFullScreenEvent& event);
#endif

    void OnTabLayoutRequest(wxCommandEvent& event);

    void LayoutTabs();
    void UpdateMaxTabContainerWidth();
    void SelectNotebookPage(wxWindow* contentPanel);

    wxPoint m_delta;
    wxStaticText* m_titleText;
    wxSimplebook* m_notebook;
    wxBoxSizer* m_sizer;
    wxSizerItem* m_leftMarginSpacer = nullptr;
    wxBoxSizer* m_tabContainer;
    wxButton* m_drawerButton;
    wxButton* m_minimizeButton = nullptr;
    wxButton* m_maximizeButton = nullptr;
    wxButton* m_closeButton = nullptr;
    wxButton* m_newTabButton;
    std::vector<ConnectInfo*> m_tabs;
    std::vector<int> m_overflowIndices;
    ConnectInfo* m_draggingTab = nullptr;
    int m_dragInsertIndex = -1;
    int m_dragIndicatorX = -1;
    wxSize m_dragTabSize;
    int m_maxTabContainerWidth;
    wxWindow* m_appWindow;
    bool m_isFullScreen;
};
