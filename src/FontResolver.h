#ifndef FONT_RESOLVER_H
#define FONT_RESOLVER_H

#include <wx/wx.h>
#include <string>

// One FreeType face selected for a style variant. When the font has no real
// bold/italic face, embolden/oblique request synthetic styling instead.
struct FontFaceRef {
    std::string path;      // empty when unresolved
    int faceIndex = 0;     // index inside a collection (.ttc/.dfont/.ttc)
    bool embolden = false; // synthesize bold via FT_GlyphSlot_Embolden
    bool oblique = false;  // synthesize italic via shear transform
};

// Resolves a wxWidgets font family name to FreeType-openable font files.
// Style bits match the atlas convention: bit0 = bold, bit1 = italic.
// Returns false when the family cannot be resolved at all; callers should
// keep their existing rasterizer as fallback.
bool ResolveTerminalFont(const wxString& familyName, FontFaceRef faces[4]);

// Opens/closes an FT_Face for a resolved ref. The face is an opaque handle
// (FT_Face) so this header stays FreeType-free; pass it back to
// FT functions only in translation units that include ft2build.h.
bool OpenFontFace(const FontFaceRef& ref, void** faceOut);
void CloseFontFace(void* face);

#endif // FONT_RESOLVER_H
