#pragma once

#include <wx/wx.h>

class UpgradeView final : public wxPanel {
public:
    explicit UpgradeView(wxWindow* parent);
    void UpdateHeading(bool active, bool signedIn, bool busy);
    wxBoxSizer* Actions() const { return actions; }
    wxStaticText* Status() const { return status; }

private:
    wxBoxSizer* actions;
    wxStaticText *heading, *subtitle, *status, *signInNote;
};

class SignInButton final : public wxButton {
public:
    SignInButton(wxWindow* parent, const wxString& label, const wxBitmapBundle& logo);

private:
#ifdef __WXMSW__
    bool MSWOnDraw(WXDRAWITEMSTRUCT* item) override;
    wxBitmapBundle logo;
    bool hovered = false;
#endif
};
