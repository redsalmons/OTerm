#pragma once

#include <wx/wx.h>

// Shows the localized OceanTerm user manual (docs/manual/<lang>.html) in a
// modal wxHtmlWindow dialog. Falls back to English when a translation is
// missing.
void ShowUserManual(wxWindow* parent);
