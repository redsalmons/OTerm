#include "UserManualDialog.h"
#include "TranslationHelper.h"
#include "UiColors.h"

#include <wx/html/htmlwin.h>
#include <wx/image.h>
#include <wx/sizer.h>
#include <wx/stdpaths.h>
#include <wx/filename.h>

void ShowUserManual(wxWindow* parent) {
    // wxHtmlWindow decodes images through wxImage, which needs explicit
    // handlers — nothing else in the app registers them.
    static bool handlersAdded = [] {
        wxImage::AddHandler(new wxPNGHandler);
        return true;
    }();
    (void)handlersAdded;
    // Same resource resolution as TranslationHelper::Load: bundled apps keep
    // resources under Contents/Resources, dev builds next to the executable.
    wxString exePath = wxStandardPaths::Get().GetExecutablePath();
    wxString manualDir;
#ifdef __WXMAC__
    if (exePath.Contains(".app/Contents/MacOS/")) {
        wxString appPath = exePath.BeforeLast('/').BeforeLast('/').BeforeLast('/');
        manualDir = appPath + "/Contents/Resources/manual";
    } else {
        manualDir = wxFileName(exePath).GetPath() + "/manual";
    }
#else
    manualDir = wxFileName(exePath).GetPath() + "/manual";
#endif

    wxString lang = TranslationHelper::CurrentLanguage();
    wxString manualPath = manualDir + "/" + lang + ".html";
    if (!wxFileExists(manualPath)) {
        manualPath = manualDir + "/en.html";
    }
    if (!wxFileExists(manualPath)) {
        wxMessageBox(TranslationHelper::Tr("userManualNotFound"),
                     TranslationHelper::Tr("userManual"), wxOK | wxICON_WARNING, parent);
        return;
    }

    const UiPalette pal = CurrentUiPalette();
    wxDialog dialog(parent, wxID_ANY, TranslationHelper::Tr("userManual"),
                    wxDefaultPosition, wxSize(820, 640));
    dialog.SetBackgroundColour(pal.bgWindow);

    wxBoxSizer* sizer = new wxBoxSizer(wxVERTICAL);
    wxHtmlWindow* html = new wxHtmlWindow(&dialog, wxID_ANY);
    html->SetBackgroundColour(pal.bgContent);
    html->LoadFile(manualPath);
    sizer->Add(html, 1, wxEXPAND | wxALL, 8);
    sizer->Add(new wxButton(&dialog, wxID_OK, TranslationHelper::Tr("ok")),
               0, wxALIGN_RIGHT | wxRIGHT | wxBOTTOM, 8);
    dialog.SetSizer(sizer);

    dialog.ShowModal();
}
