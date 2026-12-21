#include "CustomTitleBar.h"
#include "AppWindow.h"
#include "TermGLCanvas.h"
#include "TerminalPanel.h"
#include "TranslationHelper.h"
#include "SettingsDialog.h"
#include "GlobalConfig.h"
#include "DeviceListPanel.h"
#include "UserManualDialog.h"
#include "UiColors.h"
#include "AccountPanel.h"
#include "License.h"
#ifdef __WXMAC__
#include "MacTitleBar.h"
#endif
#include <wx/simplebook.h>
#include <wx/display.h>
#ifdef __WXGTK__
#include <gtk/gtk.h>
#endif
#include <algorithm>

void CustomTitleBar::CreateControls() {
    // Calculate title bar height based on DPI scale
    double dpiScale = 1.0;
#ifdef _WIN32
    if (GetHandle()) {
        dpiScale = GetDPIScaleFactor();
    } else {
        // Fallback to display DPI if handle not available
        int screenNum = wxDisplay::GetFromWindow(this);
        if (screenNum != wxNOT_FOUND) {
            wxDisplay display(screenNum);
            int dpi = display.GetPPI().GetWidth();
            dpiScale = static_cast<double>(dpi) / 96.0;
        }
    }
    if (dpiScale <= 0.0) dpiScale = 1.0;
#endif
    
    SetMinSize(wxSize(-1, static_cast<int>(32 * dpiScale)));
    auto makeButton = [this, dpiScale](const wxString& label, int width = 30) {
        const wxSize size(static_cast<int>(width * dpiScale), static_cast<int>(30 * dpiScale));
        return new wxButton(this, wxID_ANY, label, wxDefaultPosition, size, wxBORDER_NONE);
    };
    m_drawerButton = makeButton(wxString::FromUTF8("\u2630"));
#ifndef __WXMAC__
    m_minimizeButton = makeButton("_");
    m_maximizeButton = makeButton("[]");
    m_closeButton = makeButton("X");
#endif
    m_newTabButton = makeButton("+", 40);
    wxFont font = m_newTabButton->GetFont();
    font.SetWeight(wxFONTWEIGHT_BOLD);
    m_newTabButton->SetFont(font);
#ifdef __WXMSW__
    SetDoubleBuffered(true);
#elif defined(__WXGTK__)
    // GTK theme padding can otherwise clip the labels in 30 DIP controls.
    auto* css = gtk_css_provider_new();
    gtk_css_provider_load_from_data(css,
        "button { padding: 0; min-width: 0; min-height: 0; border: none; "
        "border-radius: 0; background-image: none; box-shadow: none; }", -1, nullptr);
    for (auto* button : {m_drawerButton, m_minimizeButton, m_maximizeButton, m_closeButton, m_newTabButton}) {
        gtk_style_context_add_provider(gtk_widget_get_style_context(button->GetHandle()),
                                       GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    g_object_unref(css);
#endif

    m_titleText = new wxStaticText(this, wxID_ANY, TranslationHelper::Tr("oceanTerm"));
    wxFont titleFont = m_titleText->GetFont();
    titleFont.SetWeight(wxFONTWEIGHT_BOLD);
    titleFont.SetStyle(wxFONTSTYLE_ITALIC);
    m_titleText->SetFont(titleFont);
#ifdef __WXMAC__
    m_titleText->Hide();
#endif
}

void CustomTitleBar::LayoutControls() {
    m_sizer = new wxBoxSizer(wxHORIZONTAL);
    m_sizer->Add(m_titleText, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, 20);
#ifdef __WXMAC__
    // Add left margin spacer to avoid overlapping with traffic light buttons
    m_leftMarginSpacer = m_sizer->Add(65, 0, 0, wxLEFT, 0);
#endif

    // Tab container sizer (for tabs to be inserted here)
    m_tabContainer = new wxBoxSizer(wxHORIZONTAL);
    m_sizer->Add(m_tabContainer, 0, wxALIGN_BOTTOM);

    wxBoxSizer* newTabSizer = new wxBoxSizer(wxVERTICAL);
    newTabSizer->Add(0, 2, 0, wxEXPAND);
    newTabSizer->Add(m_newTabButton, 0, wxALIGN_CENTER_HORIZONTAL);
    m_sizer->Add(newTabSizer, 0, wxALIGN_BOTTOM | wxLEFT, 8);
    m_sizer->AddStretchSpacer();

#ifndef __WXMAC__
    wxBoxSizer* buttonSizer = new wxBoxSizer(wxHORIZONTAL);
    buttonSizer->Add(m_drawerButton, 0, wxALIGN_CENTER_VERTICAL);
    buttonSizer->Add(m_minimizeButton, 0, wxALIGN_CENTER_VERTICAL);
    buttonSizer->Add(m_maximizeButton, 0, wxALIGN_CENTER_VERTICAL);
    buttonSizer->Add(m_closeButton, 0, wxALIGN_CENTER_VERTICAL);
    m_sizer->Add(buttonSizer, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 5);
#else
    // Mac: Only add drawer button (native frame has window controls)
    m_sizer->Add(m_drawerButton, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 20);
#endif

    SetSizer(m_sizer);
}

CustomTitleBar::CustomTitleBar(wxWindow* parent, wxSimplebook* notebook, wxWindow* appWindow)
    : wxPanel(parent, wxID_ANY), m_notebook(notebook), m_tabContainer(nullptr), m_appWindow(appWindow), m_isFullScreen(false) {
    CreateControls();
    LayoutControls();
    ApplyPaletteColours();

    // Re-apply theme colours when the OS appearance changes at runtime.
    Bind(wxEVT_SYS_COLOUR_CHANGED, [this](wxSysColourChangedEvent& event) {
        event.Skip();
        ApplyPaletteColours();
        Refresh();
    });

    Bind(wxEVT_PAINT, &CustomTitleBar::OnPaint, this);
    Bind(wxEVT_ERASE_BACKGROUND, &CustomTitleBar::OnEraseBackground, this);
    Bind(wxEVT_LEFT_DOWN, &CustomTitleBar::OnLeftDown, this);
    Bind(wxEVT_LEFT_UP, &CustomTitleBar::OnLeftUp, this);
    Bind(wxEVT_MOTION, &CustomTitleBar::OnMouseMove, this);
    Bind(wxEVT_SIZE, &CustomTitleBar::OnSize, this);

#ifdef __WXGTK__
    auto maximize = [this](wxMouseEvent&) { ToggleMaximize(); };
    Bind(wxEVT_LEFT_DCLICK, maximize);
    m_titleText->Bind(wxEVT_LEFT_DCLICK, maximize);
    m_titleText->Bind(wxEVT_LEFT_DOWN, &CustomTitleBar::OnLeftDown, this);
#endif
#ifndef __WXMAC__
    m_minimizeButton->Bind(wxEVT_BUTTON, &CustomTitleBar::OnMinimize, this);
    m_maximizeButton->Bind(wxEVT_BUTTON, &CustomTitleBar::OnMaximize, this);
    m_closeButton->Bind(wxEVT_BUTTON, &CustomTitleBar::OnClose, this);
#endif
    m_newTabButton->Bind(wxEVT_BUTTON, &CustomTitleBar::OnNewTabClicked, this);
    m_drawerButton->Bind(wxEVT_BUTTON, &CustomTitleBar::OnDrawerClicked, this);
#ifdef __WXMAC__
    // Native green traffic-light fullscreen doesn't go through OnMaximize —
    // catch the frame's fullscreen event so the left margin/title swap applies.
    if (GetParent()) {
        GetParent()->Bind(wxEVT_FULLSCREEN, &CustomTitleBar::OnFullScreenEvent, this);
    }
#endif
    Bind(wxEVT_TAB_CLOSE, &CustomTitleBar::OnTabClose, this);
    Bind(wxEVT_TAB_SELECTED, &CustomTitleBar::OnTabSelected, this);
    Bind(wxEVT_COMMAND_TEXT_UPDATED, &CustomTitleBar::OnTabLabelChanged, this);
    Bind(wxEVT_COMMAND_MENU_SELECTED, &CustomTitleBar::OnTabLayoutRequest, this);

    // Initialize max tab container width
    UpdateMaxTabContainerWidth();
}

void CustomTitleBar::UpdateMaxTabContainerWidth() {
    int totalWidth = GetClientSize().GetWidth();
    int titleWidth = 0;
    int newTabWidth = m_newTabButton->GetSize().GetWidth();
    int drawerWidth = m_drawerButton->GetSize().GetWidth();
    int buttonGap = 5;
    int rightButtonsWidth = drawerWidth + buttonGap;

#ifndef __WXMAC__
    titleWidth = m_titleText->GetSize().GetWidth() + 40;
    int minBtnWidth = m_minimizeButton->GetSize().GetWidth();
    int maxBtnWidth = m_maximizeButton->GetSize().GetWidth();
    int closeBtnWidth = m_closeButton->GetSize().GetWidth();
    rightButtonsWidth = drawerWidth + minBtnWidth + maxBtnWidth + closeBtnWidth + buttonGap * 4;
#else
    // Mac: traffic lights occupy ~70px at the left in windowed mode; in
    // fullscreen they are hidden and the app-name label takes their place
    if (m_isFullScreen) {
        titleWidth = m_titleText->GetSize().GetWidth() + 40;
    } else {
        totalWidth -= 70;
    }
#endif

    // Tab container max width = total width - title - new tab button - right buttons - margins
    m_maxTabContainerWidth = totalWidth - titleWidth - newTabWidth - rightButtonsWidth - 20;
}

void CustomTitleBar::LayoutTabs() {
    if (m_tabs.empty()) return;

    // Resync sizer order to match m_tabs order (tabs may have been reordered)
    // Detach all from sizer then re-add in m_tabs order
    {
        std::vector<ConnectInfo*> inSizer;
        for (size_t i = 0; i < m_tabContainer->GetItemCount(); ++i) {
            wxSizerItem* item = m_tabContainer->GetItem(i);
            if (item && item->GetWindow()) {
                inSizer.push_back(static_cast<ConnectInfo*>(item->GetWindow()));
            }
        }
        // Check if order already matches
        bool orderOk = (inSizer.size() == m_tabs.size());
        for (size_t i = 0; orderOk && i < m_tabs.size(); ++i) {
            if (inSizer[i] != m_tabs[i]) orderOk = false;
        }
        if (!orderOk) {
            // Detach all, re-add in correct order
            for (auto tab : inSizer) {
                m_tabContainer->Detach(tab);
            }
            for (auto tab : m_tabs) {
                m_tabContainer->Add(tab, 0, wxALIGN_BOTTOM | wxLEFT | wxRIGHT | wxTOP, 0);
            }
        }
    }

    UpdateMaxTabContainerWidth();
    int availWidth = m_maxTabContainerWidth;

    // Minimum tab width
    int minTabWidth = 80;

    int tabMargin = 0; // No margin to allow tabs to overlap
    
    // Refresh each tab's cached width, then accumulate to find how many fit
    std::vector<int> preferredWidths;
    for (auto tab : m_tabs) {
        preferredWidths.push_back(tab->GetPreferredWidth()); // also updates m_cachedWidth
    }

    // Determine how many tabs can be visible:
    // accumulate preferred widths; when adding the next tab would exceed availWidth
    // (even at minTabWidth), that tab and everything after overflows.
    auto calcMaxVisible = [&](const std::vector<int>& widths) -> int {
        int visibleCount = 0;
        int widthSum = 0;
        for (size_t i = 0; i < widths.size(); ++i) {
            int w = widths[i] + tabMargin;
            int minW = minTabWidth + tabMargin;
            int needed = std::max(w, minW);
            if (widthSum + needed <= availWidth) {
                widthSum += needed;
                visibleCount = (int)i + 1;
            } else {
                break;
            }
        }
        return (visibleCount == 0 && !widths.empty()) ? 1 : visibleCount;
    };

    int maxVisible = calcMaxVisible(preferredWidths);

    // Ensure the currently active tab is always within the visible range [0, maxVisible - 1]
    int activeIdx = -1;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->IsActive()) {
            activeIdx = (int)i;
            break;
        }
    }
    if (activeIdx >= maxVisible && maxVisible > 0) {
        ConnectInfo* activeTab = m_tabs[activeIdx];
        int activeWidth = preferredWidths[activeIdx];
        m_tabs.erase(m_tabs.begin() + activeIdx);
        preferredWidths.erase(preferredWidths.begin() + activeIdx);

        int insertPos = maxVisible - 1;
        while (insertPos > 0) {
            int sumBefore = 0;
            for (int i = 0; i < insertPos; ++i) {
                sumBefore += std::max(preferredWidths[i] + tabMargin, minTabWidth + tabMargin);
            }
            int activeNeeded = std::max(activeWidth + tabMargin, minTabWidth + tabMargin);
            if (sumBefore + activeNeeded <= availWidth) {
                break;
            }
            --insertPos;
        }

        m_tabs.insert(m_tabs.begin() + insertPos, activeTab);
        preferredWidths.insert(preferredWidths.begin() + insertPos, activeWidth);
        maxVisible = calcMaxVisible(preferredWidths);

        // Resync sizer order after moving activeTab
        for (auto tab : m_tabs) {
            m_tabContainer->Detach(tab);
        }
        for (auto tab : m_tabs) {
            m_tabContainer->Add(tab, 0, wxALIGN_BOTTOM | wxLEFT | wxRIGHT | wxTOP, 0);
        }
    }

    int totalTabs = (int)m_tabs.size();
    m_overflowIndices.clear();

    // Show/hide tabs based on visibility
    for (int i = 0; i < totalTabs; ++i) {
        bool visible = (i < maxVisible);
        m_tabs[i]->Show(visible);
        if (!visible) {
            m_overflowIndices.push_back(i);
        }
    }

    // Now, calculate the actual widths for visible tabs
    int visibleRequiredWidth = 0;
    for (int i = 0; i < maxVisible; ++i) {
        visibleRequiredWidth += preferredWidths[i] + tabMargin;
    }

    if (visibleRequiredWidth <= availWidth) {
        // There is enough space! Draw each visible tab at its ideal preferred width
        for (int i = 0; i < maxVisible; ++i) {
            int tabWidth = preferredWidths[i];
            m_tabs[i]->SetMinSize(wxSize(tabWidth, m_tabs[i]->GetMinSize().GetHeight()));
            m_tabs[i]->SetSize(wxSize(tabWidth, m_tabs[i]->GetSize().GetHeight()));
        }
    } else {
        // Not enough space to draw all visible tabs at preferred widths.
        // Shrink them proportionally down to minTabWidth!
        int totalMinRequired = minTabWidth * maxVisible + tabMargin * maxVisible;
        int remainingSpace = availWidth - totalMinRequired;
        if (remainingSpace < 0) remainingSpace = 0;

        int totalPreferredSlack = 0;
        for (int i = 0; i < maxVisible; ++i) {
            totalPreferredSlack += (preferredWidths[i] - minTabWidth);
        }

        float scale = (totalPreferredSlack > 0) ? (float)remainingSpace / totalPreferredSlack : 0.0f;
        if (scale > 1.0f) scale = 1.0f;

        for (int i = 0; i < maxVisible; ++i) {
            int tabWidth = minTabWidth + static_cast<int>((preferredWidths[i] - minTabWidth) * scale);
            m_tabs[i]->SetMinSize(wxSize(tabWidth, m_tabs[i]->GetMinSize().GetHeight()));
            m_tabs[i]->SetSize(wxSize(tabWidth, m_tabs[i]->GetSize().GetHeight()));
        }
    }

    // Force layout update on the container
    m_tabContainer->Layout();
    Layout();
}

void CustomTitleBar::HandleTabDragMove(ConnectInfo* draggedTab, const wxPoint& screenPos) {
    if (!draggedTab) return;
    if (m_draggingTab != draggedTab && m_tabs.size() < 2) return;

    if (m_draggingTab != draggedTab) {
        // Drag start: detach the tab from m_tabs so the rest compact,
        // then float it under the cursor like a browser tab
        auto it = std::find(m_tabs.begin(), m_tabs.end(), draggedTab);
        if (it == m_tabs.end()) return;
        m_dragInsertIndex = (int)(it - m_tabs.begin());
        m_tabs.erase(it);
        m_draggingTab = draggedTab;
        m_dragTabSize = draggedTab->GetSize();
        LayoutTabs();
        draggedTab->Raise();
    }

    // Float the dragged tab under the cursor, bottom-aligned with the bar
    wxPoint clientPos = ScreenToClient(screenPos);
    int tabW = m_dragTabSize.GetWidth();
    int tabH = m_dragTabSize.GetHeight();
    int barW = GetClientSize().GetWidth();
    int barH = GetClientSize().GetHeight();
    int x = clientPos.x - tabW / 2;
    int y = barH - tabH;
    if (x < 0) x = 0;
    if (x + tabW > barW) x = barW - tabW;
    if (y < 0) y = 0;
    draggedTab->SetPosition(wxPoint(x, y));
    draggedTab->Refresh();

    // Insertion index = number of visible tab centers left of the cursor.
    // Visible tabs form a prefix of m_tabs, so the count is also the
    // m_tabs index (clamped to the visible range, before hidden tabs).
    int insertIdx = 0;
    int visibleCount = 0;
    for (auto* tab : m_tabs) {
        if (!tab->IsShown()) break;
        ++visibleCount;
        wxRect r = tab->GetScreenRect();
        if (screenPos.x > r.GetLeft() + r.GetWidth() / 2) {
            ++insertIdx;
        }
    }
    m_dragInsertIndex = std::min(insertIdx, visibleCount);
    m_dragIndicatorX = clientPos.x;
    Refresh();
}

void CustomTitleBar::HandleTabDragEnd() {
    if (!m_draggingTab) return;

    int idx = std::max(0, std::min(m_dragInsertIndex, (int)m_tabs.size()));
    m_tabs.insert(m_tabs.begin() + idx, m_draggingTab);
    m_draggingTab = nullptr;
    m_dragInsertIndex = -1;
    m_dragIndicatorX = -1;

    LayoutTabs();
    Refresh();
}

ConnectInfo* CustomTitleBar::GetLastTab() {
    return m_tabs.empty() ? nullptr : m_tabs.back();
}

ConnectInfo* CustomTitleBar::AddTab(const wxString& label, wxWindow* contentPanel, const DeviceConfig& deviceConfig, bool showCloseButton, bool isLocalTerminal) {
    m_notebook->AddPage(contentPanel, label, false);
    ConnectInfo* newTab = new ConnectInfo(this, label, contentPanel, deviceConfig, showCloseButton, isLocalTerminal);

    // Check if there is space for one more visible tab using accumulated preferred widths
    UpdateMaxTabContainerWidth();
    int availWidth = m_maxTabContainerWidth;
    int tabMargin = 6;

    // Sum up preferred widths of currently visible tabs
    int usedWidth = 0;
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        bool isOverflow = std::find(m_overflowIndices.begin(), m_overflowIndices.end(), (int)i) != m_overflowIndices.end();
        if (!isOverflow) {
            int w = m_tabs[i]->GetCachedWidth();
            if (w <= 0) w = m_tabs[i]->GetPreferredWidth();
            usedWidth += w + tabMargin;
        }
    }
    int newTabWidth = newTab->GetPreferredWidth();

    if (usedWidth + newTabWidth + tabMargin <= availWidth) {
        // Enough space: append new tab at the end
        m_tabs.push_back(newTab);
    } else {
        // No space: insert new tab before the last visible tab so LayoutTabs
        // will show it and push the last visible tab into overflow
        int lastVisibleIdx = -1;
        for (int i = (int)m_tabs.size() - 1; i >= 0; --i) {
            bool isOverflow = std::find(m_overflowIndices.begin(), m_overflowIndices.end(), i) != m_overflowIndices.end();
            if (!isOverflow) {
                lastVisibleIdx = i;
                break;
            }
        }
        if (lastVisibleIdx != -1) {
            m_tabs.insert(m_tabs.begin() + lastVisibleIdx, newTab);
        } else {
            m_tabs.push_back(newTab);
        }
    }

    // Always add to sizer — LayoutTabs controls Show/Hide
    m_tabContainer->Add(newTab, 0, wxALIGN_BOTTOM | wxLEFT | wxRIGHT | wxTOP, 3);

    // 取消所有其他tab的高亮
    for (auto t : m_tabs) t->SetActive(false);
    // 高亮新添加的tab
    newTab->SetActive(true);

    LayoutTabs();
    Refresh();

    // Select the notebook page (also hides stray non-page children)
    SelectNotebookPage(contentPanel);

    return newTab;
}

void CustomTitleBar::OnSize(wxSizeEvent& event) {
    UpdateMaxTabContainerWidth();
    Layout();
    LayoutTabs();
    Refresh();

    // Explicitly refresh all buttons to ensure they are drawn
    m_drawerButton->Refresh();
#ifndef __WXMAC__
    m_minimizeButton->Refresh();
    m_maximizeButton->Refresh();
    m_closeButton->Refresh();
#endif
    m_newTabButton->Refresh();

    event.Skip();
}

void CustomTitleBar::OnNewTabClicked(wxCommandEvent& event) {
    wxCommandEvent newTabEvent(wxEVT_MENU, ID_NEW_TAB);
    wxPostEvent(GetParent(), newTabEvent);
}

void CustomTitleBar::OnDrawerClicked(wxCommandEvent& event) {
    wxMenu menu;
    menu.Append(ID_SETTINGS, TranslationHelper::Tr("settings"));
    menu.Append(ID_NEW_TERMINAL, TranslationHelper::Tr("deviceList"));
    menu.Append(ID_UPGRADE, License::Instance().Pro()
                ? wxString("OTerm Pro")
                : TranslationHelper::Tr("upgradeToPro"));
    menu.Append(ID_HELP, TranslationHelper::Tr("help"));

    // Hidden (overflow) tabs as flat entries — no submenu
    if (!m_overflowIndices.empty()) {
        menu.AppendSeparator();
        for (size_t i = 0; i < m_overflowIndices.size(); ++i) {
            int tabIdx = m_overflowIndices[i];
            int menuId = ID_OVERFLOW_TAB_BASE + tabIdx;
            wxString tabLabel = wxString::FromUTF8(m_tabs[tabIdx]->GetDeviceConfig().name.c_str());
            if (tabLabel.empty()) tabLabel = wxString::Format("Tab %d", tabIdx + 1);
            menu.Append(menuId, tabLabel);
            Bind(wxEVT_MENU, &CustomTitleBar::OnOverflowTabClicked, this, menuId);
        }
    }

    Bind(wxEVT_MENU, &CustomTitleBar::OnSettings, this, ID_SETTINGS);
    Bind(wxEVT_MENU, &CustomTitleBar::OnNewTerminal, this, ID_NEW_TERMINAL);
    Bind(wxEVT_MENU, &CustomTitleBar::OnUpgrade, this, ID_UPGRADE);
    Bind(wxEVT_MENU, &CustomTitleBar::OnHelp, this, ID_HELP);

    PopupMenu(&menu);

    Unbind(wxEVT_MENU, &CustomTitleBar::OnSettings, this, ID_SETTINGS);
    Unbind(wxEVT_MENU, &CustomTitleBar::OnNewTerminal, this, ID_NEW_TERMINAL);
    Unbind(wxEVT_MENU, &CustomTitleBar::OnUpgrade, this, ID_UPGRADE);
    Unbind(wxEVT_MENU, &CustomTitleBar::OnHelp, this, ID_HELP);
    for (size_t i = 0; i < m_overflowIndices.size(); ++i) {
        int menuId = ID_OVERFLOW_TAB_BASE + m_overflowIndices[i];
        Unbind(wxEVT_MENU, &CustomTitleBar::OnOverflowTabClicked, this, menuId);
    }
}

void CustomTitleBar::OnOverflowTabClicked(wxCommandEvent& event) {
    int tabIdx = event.GetId() - ID_OVERFLOW_TAB_BASE;
    if (tabIdx < 0 || tabIdx >= (int)m_tabs.size()) return;

    ConnectInfo* selectedTab = m_tabs[tabIdx];

    // Find the last currently visible tab index
    int lastVisibleIdx = -1;
    for (int i = (int)m_tabs.size() - 1; i >= 0; --i) {
        bool isOverflow = std::find(m_overflowIndices.begin(), m_overflowIndices.end(), i) != m_overflowIndices.end();
        if (!isOverflow) {
            lastVisibleIdx = i;
            break;
        }
    }

    // Move selected tab to the position of the last visible tab in m_tabs,
    // so LayoutTabs will render it visible and push the old last visible tab to overflow
    m_tabs.erase(m_tabs.begin() + tabIdx);
    int insertAt = (lastVisibleIdx != -1) ? lastVisibleIdx : (int)m_tabs.size();
    if (insertAt > (int)m_tabs.size()) insertAt = (int)m_tabs.size();
    m_tabs.insert(m_tabs.begin() + insertAt, selectedTab);

    // Activate selected tab and deactivate all others
    for (auto t : m_tabs) t->SetActive(false);
    selectedTab->SetActive(true);

    // Switch notebook to the selected tab's content panel
    // (also hides stray non-page children that may cover all pages)
    SelectNotebookPage(selectedTab->GetContentPanel());

    // Show IME input box for new active tab (terminal tabs)
    TermGLCanvas* canvas = selectedTab->GetCanvas();
    if (canvas) {
        canvas->ShowIMEInputBox();
    }

    // Set focus to search control for DeviceListPanel
    DeviceListPanel* deviceListPanel = dynamic_cast<DeviceListPanel*>(selectedTab->GetContentPanel());
    if (deviceListPanel) {
        deviceListPanel->SetFocusToSearch();
    }

    LayoutTabs();
    Refresh();
}

namespace {

// Repaint every terminal canvas so theme changes apply immediately; colours
// are resolved against GlobalConfig at render time.
void RefreshAllCanvases(wxWindow* win) {
    for (wxWindow* child : win->GetChildren()) {
        if (auto* canvas = dynamic_cast<TermGLCanvas*>(child)) {
            canvas->Refresh();
        }
        RefreshAllCanvases(child);
    }
}

} // namespace

void CustomTitleBar::OnSettings(wxCommandEvent& event) {
    SettingsDialog dialog(this);
    if (dialog.ShowModal() == wxID_OK) {
        // Language changed, need to refresh UI
        // Send event to parent to refresh
        wxCommandEvent refreshEvent(wxEVT_COMMAND_MENU_SELECTED, wxID_REFRESH);
        wxPostEvent(GetParent(), refreshEvent);

        if (m_notebook) {
            RefreshAllCanvases(m_notebook);
        }
    }
}

void CustomTitleBar::OnNewTerminal(wxCommandEvent& event) {
    // Open the device list dialog directly
    wxCommandEvent newTabEvent(wxEVT_MENU, wxID_NEW);
    wxPostEvent(GetParent(), newTabEvent);
}

void CustomTitleBar::OnUpgrade(wxCommandEvent& event) {
    // The account panel covers all three states: sign-in prompt,
    // "Upgrade to Pro" (IAP on MAS builds, Creem checkout elsewhere),
    // or the activated Pro status once purchased.
    wxDialog dialog(this, wxID_ANY, TranslationHelper::Tr("upgradeToPro"),
                    wxDefaultPosition, wxDefaultSize,
                    wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(CreateAccountPanel(&dialog), 1, wxEXPAND | wxALL, 8);
    dialog.SetSizerAndFit(sizer);
    // Fit can come out cramped once hidden controls collapse; give the
    // dialog a reasonable minimum so buttons are never clipped.
    const wxSize minSize = dialog.FromDIP(wxSize(640, 720));
    if (dialog.GetSize().x < minSize.x || dialog.GetSize().y < minSize.y)
        dialog.SetSize(minSize);
    dialog.SetMinSize(minSize);
    dialog.CentreOnParent();
    dialog.ShowModal();
}

void CustomTitleBar::OnHelp(wxCommandEvent& event) {
    ShowUserManual(this);
}

void CustomTitleBar::CloseTab(wxWindow* contentPanel) {
    // If closing the last tab, create a new local tab first
    if (m_tabs.size() <= 1) {
        // Send synchronous event to AppWindow to create a new local tab
        wxCommandEvent createEvent(wxEVT_CREATE_LOCAL_TAB);
        GetParent()->GetEventHandler()->ProcessEvent(createEvent);
    }

    int tabIndex = -1;
    int currentActiveIndex = -1;

    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i]->GetContentPanel() == contentPanel) {
            tabIndex = (int)i;
        }
        if (m_tabs[i]->IsActive()) {
            currentActiveIndex = (int)i;
        }
    }

    if (tabIndex != -1) {
        bool closingActiveTab = (tabIndex == currentActiveIndex);

        // If closing the active tab, switch to another tab first
        if (closingActiveTab) {
            int nextTabIndex = -1;
            if (m_tabs.size() > 1) {
                if (tabIndex < (int)m_tabs.size() - 1) {
                    nextTabIndex = tabIndex + 1;
                } else if (tabIndex > 0) {
                    nextTabIndex = tabIndex - 1;
                }
            }

            if (nextTabIndex != -1 && nextTabIndex < (int)m_tabs.size()) {
                SelectNotebookPage(m_tabs[nextTabIndex]->GetContentPanel());
            } else if (m_tabs.size() > 0) {
                SelectNotebookPage(m_tabs[0]->GetContentPanel());
            }
        }

        // Remove the page by finding it directly in the notebook
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i) {
            if (m_notebook->GetPage(i) == contentPanel) {
                m_notebook->RemovePage(i);
                break;
            }
        }

        ConnectInfo* tab = m_tabs[tabIndex];
        
        // Stop threads immediately before destruction to prevent delayed cleanup
        wxWindow* contentPanel = tab->GetContentPanel();
        if (contentPanel) {
            TerminalPanel* terminalPanel = dynamic_cast<TerminalPanel*>(contentPanel);
            if (terminalPanel) {
                terminalPanel->Shutdown();
                TermGLCanvas* canvas = terminalPanel->GetCanvas();
                if (canvas) {
                    canvas->StopThreads();
                }
            }
            // Destroy the panel — RemovePage only detaches it from the book,
            // leaving it as a hidden child of m_notebook (HWND/GL leak that
            // accumulates over time and eventually breaks page switching)
            contentPanel->Destroy();
        }
        
        m_tabs.erase(m_tabs.begin() + tabIndex);
        m_tabContainer->Detach(tab);
        tab->Destroy();

        // Force layout refresh to prevent white screen
        Layout();
        Refresh();

        LayoutTabs();
    }
}

void CustomTitleBar::OnTabClose(wxCommandEvent& event) {
    ConnectInfo* tab = (ConnectInfo*)event.GetEventObject();

    // If closing the last tab, create a new local tab first
    if (m_tabs.size() <= 1) {
        // Send synchronous event to AppWindow to create a new local tab
        wxCommandEvent createEvent(wxEVT_CREATE_LOCAL_TAB);
        GetParent()->GetEventHandler()->ProcessEvent(createEvent);
    }

    int tabIndex = -1;
    int currentActiveIndex = -1;

    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i] == tab) {
            tabIndex = (int)i;
        }
        if (m_tabs[i]->IsActive()) {
            currentActiveIndex = (int)i;
        }
    }

    if (tabIndex != -1) {
        wxWindow* contentPanel = m_tabs[tabIndex]->GetContentPanel();

        // Check if we're closing the currently active tab
        bool closingActiveTab = (tabIndex == currentActiveIndex);

        // If closing the active tab, switch to another tab first
        if (closingActiveTab) {
            int nextTabIndex = -1;
            if (m_tabs.size() > 1) {
                // Try to switch to the next tab, or the previous tab if this is the last one
                if (tabIndex < (int)m_tabs.size() - 1) {
                    nextTabIndex = tabIndex; // Next tab will be at same index after erase
                } else if (tabIndex > 0) {
                    nextTabIndex = tabIndex - 1; // Previous tab
                }
            }

            if (nextTabIndex != -1 && nextTabIndex < (int)m_tabs.size()) {
                SelectNotebookPage(m_tabs[nextTabIndex]->GetContentPanel());
            } else if (m_tabs.size() > 0) {
                SelectNotebookPage(m_tabs[0]->GetContentPanel());
            }
        }

        // Remove the page by finding it directly in the notebook
        for (size_t i = 0; i < m_notebook->GetPageCount(); ++i) {
            if (m_notebook->GetPage(i) == contentPanel) {
                m_notebook->RemovePage(i);
                break;
            }
        }

        // Stop threads immediately before destruction to prevent delayed cleanup
        wxWindow* tabContentPanel = tab->GetContentPanel();
        if (tabContentPanel) {
            TerminalPanel* terminalPanel = dynamic_cast<TerminalPanel*>(tabContentPanel);
            if (terminalPanel) {
                terminalPanel->Shutdown();
                TermGLCanvas* canvas = terminalPanel->GetCanvas();
                if (canvas) {
                    canvas->StopThreads();
                }
            }
            // Destroy the panel — RemovePage only detaches it from the book,
            // leaving it as a hidden child of m_notebook (HWND/GL leak that
            // accumulates over time and eventually breaks page switching)
            tabContentPanel->Destroy();
        }

        m_tabs.erase(m_tabs.begin() + tabIndex);
        m_tabContainer->Detach(tab);
        tab->Destroy();

        // Force layout refresh to prevent white screen
        Layout();
        Refresh();

        LayoutTabs();
    }
}

void CustomTitleBar::OnTabSelected(wxCommandEvent& event) {
    ConnectInfo* tab = (ConnectInfo*)event.GetEventObject();
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        if (m_tabs[i] == tab) {
            // Select the notebook page for this tab's content panel
            // (SelectNotebookPage also hides stray non-page children that
            // would otherwise stay on top of every page and make tab
            // switching appear broken)
            SelectNotebookPage(m_tabs[i]->GetContentPanel());
            for (auto t : m_tabs) t->SetActive(false);
            tab->SetActive(true);

            break;
        }
    }
}

void CustomTitleBar::NotifyAllTabsResize() {
    // 先Layout确保所有tab都被正确布局
    m_notebook->Layout();
    
    // 通知所有tab调整大小
    for (auto tab : m_tabs) {
        TermGLCanvas* canvas = tab->GetCanvas();
        if (canvas) {
            // 不再进行SetSelection切换，直接对page应用notebook的ClientSize并布局
            int pageIndex = FindNotebookPage(canvas);
            if (pageIndex != wxNOT_FOUND) {
                wxWindow* page = m_notebook->GetPage(pageIndex);
                if (page) {
                    page->SetSize(m_notebook->GetClientSize());
                    page->Layout();
                }
                
                wxSize size = canvas->GetSize();
                
                float dpiScale = canvas->GetTerminalScale();
                int terminalFontSize = canvas->GetTerminalFontSize();
                const float coordinateScale = canvas->GetTerminalScale(TermGLCanvas::ScaleUsage::Coordinates);
                size = wxSize(wxRound(size.x * coordinateScale), wxRound(size.y * coordinateScale));

                // Calculate cell size based on actual canvas metrics or fallback
                float cellWidth = (canvas->m_cellWidth > 0) ? canvas->m_cellWidth : (terminalFontSize / 2);
                int cellHeight = (canvas->m_cellHeight > 0) ? canvas->m_cellHeight : terminalFontSize;

                if (canvas->m_cellWidth <= 0 && cellWidth < 6) cellWidth = 6;
                if (canvas->m_cellHeight <= 0 && cellHeight < 12) cellHeight = 12;

                // Account for margins (8px left/right, 4px top/bottom, DPI-scaled)
                int margin_x = static_cast<int>(8 * dpiScale);
                int margin_y = static_cast<int>(4 * dpiScale);

                int availableHeight = size.GetHeight() - margin_y * 2;
                int availableWidth = size.GetWidth() - margin_x * 2;
                if (availableHeight < 100) availableHeight = 100;
                if (availableWidth < 100) availableWidth = 100;

                int rows = availableHeight / cellHeight;
                int cols = availableWidth / cellWidth;
                if (rows < 10) rows = 10;
                if (cols < 40) cols = 40;
                
                TerminalPanel* terminalPanel = dynamic_cast<TerminalPanel*>(tab->GetContentPanel());
                if (terminalPanel) {
                    ITerminalContainer* container = terminalPanel->GetTerminalContainer();
                    if (container) {
                        container->Resize(rows, cols);
                    }
                }
            }
        }
    }
}

void CustomTitleBar::OnTabLabelChanged(wxCommandEvent& event) {
    ConnectInfo* tab = dynamic_cast<ConnectInfo*>(event.GetEventObject());
    if (!tab) return;
    
    wxString newLabel = event.GetString();
    wxWindow* contentPanel = tab->GetContentPanel();
    if (!contentPanel) return;
    
    // Find the notebook page index for this content panel
    int pageIndex = FindNotebookPage(contentPanel);
    if (pageIndex != wxNOT_FOUND) {
        m_notebook->SetPageText(pageIndex, newLabel);
    }
    
    // Relayout tabs to accommodate new label width
    LayoutTabs();
}

void CustomTitleBar::OnTabLayoutRequest(wxCommandEvent& event) {
    if (event.GetInt() == 1) {
        // Tab label changed, relayout tabs
        LayoutTabs();
    }
}

void CustomTitleBar::OnMinimize(wxCommandEvent& event) {
    ((wxFrame*)GetParent())->Iconize(true);
}

void CustomTitleBar::OnMaximize(wxCommandEvent& event) {
    ToggleMaximize();
}

void CustomTitleBar::ToggleMaximize() {
    wxFrame* frame = (wxFrame*)GetParent();

#ifndef __WXMAC__
    if (frame->IsFullScreen()) {
        frame->ShowFullScreen(false);
        m_isFullScreen = false;
    } else {
        bool maximize = !frame->IsMaximized();
        frame->Maximize(maximize);
        m_isFullScreen = maximize;
    }
    Layout();
    Refresh();
#else
    if (frame->IsFullScreen()) {
        frame->ShowFullScreen(false);
        m_isFullScreen = false;
        // Hide native title bar title and restore left margin for traffic lights
        SetMacTitleBarVisible(GetParent()->GetHandle(), false);
        if (m_titleText) {
            m_titleText->Hide();
        }
        if (m_leftMarginSpacer) {
            m_leftMarginSpacer->Show(true);
        }
        Layout();
        Refresh();
    } else {
        frame->ShowFullScreen(true);
        m_isFullScreen = true;
        // Use CallAfter to ensure this happens after fullscreen transition
        CallAfter([this]() {
            // Show native title bar title in fullscreen (traffic lights are hidden)
            SetMacTitleBarVisible(GetParent()->GetHandle(), true);
            // Show app name where the traffic-light margin was, so the area
            // before the first tab isn't blank
            if (m_titleText) {
                m_titleText->Show();
            }
            if (m_leftMarginSpacer) {
                m_leftMarginSpacer->Show(false);
            }
            Layout();
            Refresh();
        });
    }
#endif
}

#ifdef __WXMAC__
void CustomTitleBar::OnFullScreenEvent(wxFullScreenEvent& event) {
    m_isFullScreen = event.IsFullScreen();
    CallAfter([this]() {
        if (m_isFullScreen) {
            SetMacTitleBarVisible(GetParent()->GetHandle(), true);
            if (m_titleText) {
                m_titleText->Show();
            }
            if (m_leftMarginSpacer) {
                m_leftMarginSpacer->Show(false);
            }
        } else {
            SetMacTitleBarVisible(GetParent()->GetHandle(), false);
            if (m_titleText) {
                m_titleText->Hide();
            }
            if (m_leftMarginSpacer) {
                m_leftMarginSpacer->Show(true);
            }
        }
        Layout();
        LayoutTabs();
        Refresh();
    });
}
#endif

void CustomTitleBar::OnClose(wxCommandEvent& event) {
    GetParent()->Close();
}

void CustomTitleBar::ApplyPaletteColours() {
    const UiPalette pal = CurrentUiPalette();
    SetBackgroundColour(pal.titleBg);
    if (m_titleText) {
        m_titleText->SetForegroundColour(pal.textPrimary);
        m_titleText->Refresh();
    }
    m_drawerButton->SetBackgroundColour(pal.tabHover);
    m_drawerButton->SetForegroundColour(pal.textPrimary);
    if (m_minimizeButton) {
        m_minimizeButton->SetBackgroundColour(pal.tabHover);
        m_minimizeButton->SetForegroundColour(pal.textPrimary);
    }
    if (m_maximizeButton) {
        m_maximizeButton->SetBackgroundColour(pal.tabHover);
        m_maximizeButton->SetForegroundColour(pal.textPrimary);
    }
    if (m_closeButton) {
        // Red close button follows the platform convention in both modes.
        m_closeButton->SetBackgroundColour(wxColour(255, 0, 0));
        m_closeButton->SetForegroundColour(wxColour(255, 255, 255));
    }
    m_newTabButton->SetBackgroundColour(pal.titleBg);
    m_newTabButton->SetForegroundColour(pal.textPrimary);
}

void CustomTitleBar::OnPaint(wxPaintEvent& event) {
    wxPaintDC dc(this);

    wxSize clientSize = GetClientSize();
    dc.SetBackground(wxBrush(CurrentUiPalette().titleBg));
    dc.Clear();

    // Drag insertion indicator
    if (m_dragIndicatorX >= 0) {
        dc.SetPen(wxPen(CurrentUiPalette().accent, 2));
        dc.DrawLine(m_dragIndicatorX, 0, m_dragIndicatorX, clientSize.y);
    }
}

void CustomTitleBar::OnEraseBackground(wxEraseEvent& event) {
    // Do nothing - prevent system background erasing to avoid flickering and artifacts
    // Don't call event.Skip() to tell wxWidgets we handle background ourselves
}

void CustomTitleBar::OnLeftDown(wxMouseEvent& event) {
    // Only capture if not clicking on a button
    wxWindow* clickedWindow = wxDynamicCast(event.GetEventObject(), wxWindow);
    if (clickedWindow && (clickedWindow == m_drawerButton ||
                          clickedWindow == m_newTabButton
#ifndef __WXMAC__
                          || clickedWindow == m_minimizeButton ||
                          clickedWindow == m_maximizeButton ||
                          clickedWindow == m_closeButton
#endif
                          )) {
        event.Skip();
        return;
    }

    // Wayland only allows interactive moves initiated by the compositor.
#ifdef __WXGTK__
    const auto point = wxGetMousePosition();
    gtk_window_begin_move_drag(GTK_WINDOW(GetParent()->GetHandle()), 1,
                               point.x, point.y, event.GetTimestamp());
    return;
#elif defined(__WXMAC__)
    event.Skip();
    return;
#endif

    // Capture mouse for dragging (Windows only)
    CaptureMouse();
    // Calculate offset: mouse position relative to window top-left corner
    wxPoint mouseScreenPos = wxGetMousePosition();
    wxPoint windowScreenPos = GetParent()->GetPosition();
    m_delta = mouseScreenPos - windowScreenPos;
}

void CustomTitleBar::OnLeftUp(wxMouseEvent& event) {
    if (HasCapture()) {
        ReleaseMouse();
    }
}

void CustomTitleBar::OnMouseMove(wxMouseEvent& event) {
    if (event.Dragging() && HasCapture()) {
        wxPoint currentMousePos = wxGetMousePosition();
        wxPoint newWindowPos = currentMousePos - m_delta;
        GetParent()->Move(newWindowPos);
    }
}

int CustomTitleBar::FindNotebookPage(wxWindow* contentPanel) const {
    if (!contentPanel || !m_notebook) return wxNOT_FOUND;
    wxWindow* current = contentPanel;
    while (current) {
        int index = m_notebook->FindPage(current);
        if (index != wxNOT_FOUND) {
            return index;
        }
        current = current->GetParent();
        if (current == m_notebook) break;
    }
    return wxNOT_FOUND;
}

void CustomTitleBar::SelectNotebookPage(wxWindow* contentPanel) {
    if (!contentPanel || !m_notebook) return;
    int notebookIndex = FindNotebookPage(contentPanel);
    if (notebookIndex == wxNOT_FOUND) return;

    wxWindow* targetPage = m_notebook->GetPage(notebookIndex);
    m_notebook->SetSelection(notebookIndex);

    // Ensure only targetPage is visible among all children of m_notebook
    wxWindowList& children = m_notebook->GetChildren();
    for (wxWindowList::iterator it = children.begin(); it != children.end(); ++it) {
        wxWindow* child = *it;
        if (child && child != targetPage && child->IsShown()) {
            child->Hide();
        }
    }

    if (targetPage) {
        targetPage->SetSize(m_notebook->GetClientSize());
        if (!targetPage->IsShown()) {
            targetPage->Show(true);
        }
        targetPage->Layout();
        targetPage->Refresh();
    }
}
