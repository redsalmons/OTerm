#ifndef SETTINGSDIALOG_H
#define SETTINGSDIALOG_H

#include <wx/dialog.h>
#include <wx/choice.h>
#include <wx/button.h>
#include <wx/spinctrl.h>
#include <wx/textctrl.h>
#include <wx/stattext.h>
#include <wx/checkbox.h>
#include <wx/scrolwin.h>
#include <wx/sizer.h>

class SettingsDialog : public wxDialog {
public:
    SettingsDialog(wxWindow* parent);
    virtual ~SettingsDialog();

private:
    wxChoice* m_languageChoice;
    wxChoice* m_themeChoice;
    wxStaticText* m_themePreview;
    wxButton* m_fontButton;
    wxStaticText* m_fontDisplayText;
    wxSpinCtrl* m_fontSizeSpin;

    // Sync tab
    wxPanel* m_syncPanel = nullptr;
    wxStaticText* m_syncStatusText = nullptr;
    wxStaticText* m_syncJoinHint = nullptr;
    wxCheckBox* m_syncEnableCheck = nullptr;
    wxScrolledWindow* m_syncDeviceList = nullptr;
    wxFlexGridSizer* m_syncDeviceGrid = nullptr;
    wxSizer* m_syncMemberSizer = nullptr;

    wxPanel* CreateSyncPanel(wxWindow* parent);
    void UpdateSyncPanel();

    void OnOK(wxCommandEvent& event);
    void OnCancel(wxCommandEvent& event);
    void OnFontButtonClicked(wxCommandEvent& event);
    void OnThemeChanged(wxCommandEvent& event);
    void UpdateThemePreview();

    wxDECLARE_EVENT_TABLE();
};

#endif
