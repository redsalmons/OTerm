#include "UpgradeView.h"
#include "UpgradeMark.h"
#include "TranslationHelper.h"
#include <wx/dcbuffer.h>
#include <wx/graphics.h>
#include <wx/hyperlink.h>
#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif
#include <algorithm>
#include <memory>

namespace {
wxString tr(const char* text) { return TranslationHelper::Tr(text); }
bool dark() { return wxSystemSettings::GetAppearance().IsDark(); }
wxColour ink() { return dark() ? "#F1F5F9" : "#142B40"; }
wxColour muted() { return dark() ? "#B4C4D3" : "#53697C"; }

class Benefits final : public wxPanel {
public:
    explicit Benefits(wxWindow* parent) : wxPanel(parent) {
        SetBackgroundStyle(wxBG_STYLE_PAINT);
        SetMinSize(FromDIP(wxSize(310, 392)));
        Bind(wxEVT_PAINT, &Benefits::Paint, this);
        Bind(wxEVT_SIZE, [this](wxSizeEvent& e) { Refresh(); e.Skip(); });
    }

private:
    // The app registers wxImage handlers lazily (see SignInBitmap and
    // UserManualDialog); without this the decode fails and the invalid
    // bitmap crashes wxGDIPlusContext::DrawBitmap on first paint.
    static wxBitmap LoadMark() {
        static const bool pngReady = [] {
            if (!wxImage::FindHandler(wxBITMAP_TYPE_PNG))
                wxImage::AddHandler(new wxPNGHandler);
            return true;
        }();
        (void)pngReady;
        return wxBitmap::NewFromPNGData(upgradeMark, sizeof(upgradeMark));
    }
    wxBitmap mark = LoadMark();
    void Paint(wxPaintEvent&) {
        wxAutoBufferedPaintDC dc(this);
        std::unique_ptr<wxGraphicsContext> g(wxGraphicsContext::Create(dc));
        const auto [w, h] = GetClientSize();
        const int x = FromDIP(30);
        const int y = (h - FromDIP(326)) / 2;
        g->SetPen(*wxTRANSPARENT_PEN);
        g->SetBrush(g->CreateLinearGradientBrush(0, 0, w, h, "#102A43", "#125369"));
        g->DrawRectangle(0, 0, w, h);
        // Contours echo the wave in the application mark.
        g->SetPen(wxPen(wxColour(96, 222, 218, 55), FromDIP(1)));
        for (int i = 0; i < 8; ++i) {
            auto wave = g->CreatePath();
            wave.MoveToPoint(0, h + FromDIP(5 + i * 6));
            wave.AddCurveToPoint(w * .45, h - FromDIP(66), w * .64, h + FromDIP(55),
                                 w, h - FromDIP(69 - i * 7));
            g->StrokePath(wave);
        }
        if (mark.IsOk())
            g->DrawBitmap(mark, x - FromDIP(6), y - FromDIP(6), FromDIP(60), FromDIP(60));
        g->SetFont(GetFont().Scaled(1.75).Bold(), *wxWHITE);
        g->DrawText("OceanTerm Pro", x, y + FromDIP(60));
        g->SetFont(GetFont().Scaled(1.1), "#9DECE4");
        g->DrawText(tr("Pay once, use for life"), x, y + FromDIP(98));
        int row = y + FromDIP(152);
        g->SetFont(GetFont().Scaled(1.05), *wxWHITE);
        g->SetPen(wxPen("#64ECD0", FromDIP(2)));
        for (const auto* label : {"No subscription", "End-to-end encrypted sync",
                                  "One license across devices", "Future Pro updates included"}) {
            const int mid = row + GetCharHeight() / 2;
            g->StrokeLine(x, mid, x + FromDIP(4), mid + FromDIP(4));
            g->StrokeLine(x + FromDIP(4), mid + FromDIP(4), x + FromDIP(12), mid - FromDIP(5));
            g->DrawText(tr(label), x + FromDIP(24), row);
            row += FromDIP(32);
        }
        g->SetFont(GetFont().Scaled(.93), "#BDDCE6");
        g->DrawText("macOS   /   Windows   /   Linux", x, y + FromDIP(302));
    }
};
}

SignInButton::SignInButton(wxWindow* parent, const wxString& label, const wxBitmapBundle& image)
    : wxButton(parent, wxID_ANY, label) {
#ifdef __WXMSW__
    logo = image;
    MakeOwnerDrawn();
    Bind(wxEVT_ENTER_WINDOW, [this](wxMouseEvent& e) { hovered = true; Refresh(); e.Skip(); });
    Bind(wxEVT_LEAVE_WINDOW, [this](wxMouseEvent& e) { hovered = false; Refresh(); e.Skip(); });
#else
    SetBitmap(image, wxLEFT);
    SetBitmapMargins(FromDIP(8), 0);
#endif
    SetMinSize(wxSize(std::max(FromDIP(240), GetTextExtent(label).x + FromDIP(72)), FromDIP(44)));
}

#ifdef __WXMSW__
bool SignInButton::MSWOnDraw(WXDRAWITEMSTRUCT* item) {
    const auto& draw = *reinterpret_cast<DRAWITEMSTRUCT*>(item);
    std::unique_ptr<wxGraphicsContext> g(wxGraphicsContext::CreateFromNativeHDC(draw.hDC));
    const auto [w, h] = GetClientSize();
    const bool focus = draw.itemState & ODS_FOCUS;
    const bool pressed = draw.itemState & ODS_SELECTED;
    const bool hot = IsEnabled() && (hovered || pressed || focus);
    const wxColour accent = dark() ? "#72C7FF" : "#1872C5";
    const wxColour border = dark() ? "#48596A" : "#CDD8E2";
    const wxColour surface = dark() ? "#223245" : "#FFFFFF";
    const wxColour hover = dark() ? "#283F59" : "#EFF7FF";
    const int edge = FromDIP(focus ? 2 : 1);
    g->SetPen(*wxTRANSPARENT_PEN);
    g->SetBrush(wxBrush(GetParent()->GetBackgroundColour()));
    g->DrawRectangle(0, 0, w, h);
    g->SetPen(wxPen(hot ? accent : border, edge));
    g->SetBrush(wxBrush(hot ? hover : surface));
    g->DrawRoundedRectangle(edge * .5, edge * .5, w - edge, h - edge, FromDIP(8));
    const int size = FromDIP(20), gap = FromDIP(10);
    const auto label = GetLabelText();
    g->SetFont(GetFont(), IsEnabled() ? ink() : muted());
    double tw, th;
    g->GetTextExtent(label, &tw, &th);
    const int x = wxRound((w - size - gap - tw) / 2);
    const int y = h / 2 + (pressed ? FromDIP(1) : 0);
    auto image = logo.GetBitmap(wxSize(size, size));
    if (!IsEnabled()) image = image.ConvertToDisabled();
    if (image.IsOk())
        g->DrawBitmap(image, x, y - size / 2, size, size);
    g->DrawText(label, x + size + gap, y - wxRound(th / 2));
    return true;
}
#endif

UpgradeView::UpgradeView(wxWindow* parent) : wxPanel(parent) {
    SetBackgroundColour(dark() ? "#152231" : "#FFFFFF");
    auto root = new wxBoxSizer(wxVERTICAL);
    auto columns = new wxBoxSizer(wxHORIZONTAL);
    columns->Add(new Benefits(this), 4, wxEXPAND);
    auto right = new wxBoxSizer(wxVERTICAL);
    right->AddStretchSpacer();
    auto line = [&](double scale, int bottom) {
        auto text = new wxStaticText(this, wxID_ANY, "", wxDefaultPosition, wxDefaultSize,
                                     wxALIGN_CENTER_HORIZONTAL | wxST_NO_AUTORESIZE);
        text->SetFont(GetFont().Scaled(scale));
        text->SetForegroundColour(muted());
        right->Add(text, 0, wxEXPAND | wxBOTTOM, FromDIP(bottom));
        return text;
    };
    heading = line(1.45, 6);
    heading->SetFont(heading->GetFont().Bold());
    heading->SetForegroundColour(ink());
    subtitle = line(1, 16);
    status = line(1, 12);
    actions = new wxBoxSizer(wxVERTICAL);
    right->Add(actions, 0, wxEXPAND);
    signInNote = line(.92, 0);
    signInNote->SetLabelText(tr("OceanTerm never receives your password."));
    right->AddStretchSpacer();
    columns->Add(right, 5, wxEXPAND | wxLEFT | wxRIGHT, FromDIP(40));
    root->Add(columns, 1, wxEXPAND);
    auto footer = new wxBoxSizer(wxHORIZONTAL);
    auto note = new wxStaticText(this, wxID_ANY, tr("Account-bound license. Non-transferable. Refunds revoke Pro access."));
    note->SetForegroundColour(muted());
    note->SetFont(GetFont().Scaled(.92));
    footer->Add(note, 0, wxALIGN_CENTER_VERTICAL);
    footer->AddStretchSpacer();
    auto site = new wxHyperlinkCtrl(this, wxID_ANY, "oterm-home.freedomsalmon.com",
                                    "https://oterm-home.freedomsalmon.com/");
    site->SetNormalColour(dark() ? "#72C7FF" : "#1262AE");
    footer->Add(site, 0, wxALIGN_CENTER_VERTICAL);
    auto privacy = new wxHyperlinkCtrl(this, wxID_ANY, tr("Privacy policy"),
                                       "https://oterm-home.freedomsalmon.com/privacy");
    privacy->SetNormalColour(dark() ? "#72C7FF" : "#1262AE");
    footer->Add(privacy, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    root->Add(footer, 0, wxEXPAND | wxALL, FromDIP(14));
    SetMinSize(FromDIP(wxSize(720, 440)));
    SetSizer(root);
}

void UpgradeView::UpdateHeading(bool active, bool signedIn, bool busy) {
    heading->SetLabelText(tr(active ? "OceanTerm Pro is active" :
                             signedIn ? "Upgrade to Pro" : "Welcome to OceanTerm"));
    subtitle->SetLabelText(tr("Sign in to purchase or restore Pro"));
    subtitle->Show(!active && !signedIn && !busy);
    signInNote->Show(!signedIn && !busy);
    status->Show(!status->GetLabel().empty());
    InvalidateBestSize();
    Layout();
}
