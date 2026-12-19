#include "IFontRenderer.h"
#include "PixelFont.h"
#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYNTHESIS_H
#include <unordered_map>

namespace {

using FontSet = std::unique_ptr<FcFontSet, decltype(&FcFontSetDestroy)>;
using Face = std::unique_ptr<FT_FaceRec, decltype(&FT_Done_Face)>;

FontSet MatchFonts(const std::string& family, int style) {
    auto query = FcPatternCreate();
    for (auto name : {family.c_str(), "monospace", "Noto Sans Mono CJK SC"})
        FcPatternAddString(query, FC_FAMILY, reinterpret_cast<const FcChar8*>(name));
    FcPatternAddInteger(query, FC_WEIGHT, style & 1 ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
    FcPatternAddInteger(query, FC_SLANT, style & 2 ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcPatternAddBool(query, FC_SCALABLE, FcTrue);
    FcConfigSubstitute(nullptr, query, FcMatchPattern);
    FcDefaultSubstitute(query);
    FcResult result;
    // Keep the highest-ranked face for each additional range of characters.
    FontSet fonts(FcFontSort(nullptr, query, FcTrue, nullptr, &result), FcFontSetDestroy);
    FcPatternDestroy(query);
    return fonts;
}

class FreeTypeRenderer final : public IFontRenderer {
public:
    bool Initialize(const FontConfig& config) override;
    FontMetrics GetFontMetrics() const override { return m_metrics; }
    GlyphBitmap Rasterize(char32_t codepoint, int style) override;

private:
    FT_Face Resolve(char32_t codepoint, int style);
    FT_Face Open(FcPattern* pattern);

    std::unique_ptr<FT_LibraryRec_, decltype(&FT_Done_FreeType)> m_library{nullptr, FT_Done_FreeType};
    std::vector<FontSet> m_fonts;
    std::unordered_map<FcPattern*, Face> m_faces;
    FontMetrics m_metrics{};
    int m_pixels = 0;
};

FT_Face FreeTypeRenderer::Open(FcPattern* pattern) {
    auto cached = m_faces.find(pattern);
    if (cached != m_faces.end()) return cached->second.get();

    FcChar8* path;
    int index = 0;
    if (FcPatternGetString(pattern, FC_FILE, 0, &path) != FcResultMatch) return nullptr;
    FcPatternGetInteger(pattern, FC_INDEX, 0, &index);
    FT_Face raw;
    if (FT_New_Face(m_library.get(), reinterpret_cast<const char*>(path), index, &raw))
        return nullptr;
    Face face(raw, FT_Done_Face);
    if (FT_Set_Pixel_Sizes(raw, 0, m_pixels)) return nullptr;
    m_faces.emplace(pattern, std::move(face));
    return raw;
}

FT_Face FreeTypeRenderer::Resolve(char32_t codepoint, int style) {
    const auto& set = m_fonts[style];
    for (int i = 0; i < set->nfont; ++i) {
        FcPattern* pattern = set->fonts[i];
        FcCharSet* chars;
        if (FcPatternGetCharSet(pattern, FC_CHARSET, 0, &chars) != FcResultMatch ||
            !FcCharSetHasChar(chars, codepoint)) continue;
        auto face = Open(pattern);
        if (face && FT_Get_Char_Index(face, codepoint)) return face;
    }
    return nullptr;
}

bool FreeTypeRenderer::Initialize(const FontConfig& config) {
    m_faces.clear();
    m_fonts.clear();
    FT_Library library;
    if (FT_Init_FreeType(&library)) return false;
    m_library.reset(library);
    m_pixels = config.size;
    for (int style = 0; style < 4; ++style) {
        m_fonts.push_back(MatchFonts(config.family, style));
        if (!m_fonts.back() || !m_fonts.back()->nfont) return false;
    }
    auto primary = Resolve(U'0', 0);
    if (!primary) return false;
    float advance = 0;
    for (auto c : {U'0', U'M', U'i', U'W'}) {
        if (FT_Load_Char(primary, c, FT_LOAD_TARGET_LIGHT)) return false;
        advance = std::max(advance, primary->glyph->linearHoriAdvance / 65536.f);
    }
    const auto& metrics = primary->size->metrics;
    const float ascent = metrics.ascender / 64.f;
    const float descent = -metrics.descender / 64.f;
    const std::string key = "FreeType:" + config.family + ":" + primary->family_name;
    m_metrics = PixelMetrics(key, advance, ascent, descent,
                             metrics.height / 64.f - ascent - descent);
    return advance > 0;
}

GlyphBitmap FreeTypeRenderer::Rasterize(char32_t codepoint, int style) {
    FT_Face face = Resolve(codepoint, style);
    if (!face) face = Resolve(U'0', 0); // Render the primary face's .notdef.
    if (FT_Load_Char(face, codepoint, FT_LOAD_TARGET_LIGHT | FT_LOAD_NO_BITMAP)) return {};
    FT_GlyphSlot slot = face->glyph;
    float advance = slot->linearHoriAdvance / 65536.f;
    if ((style & 1) && !(face->style_flags & FT_STYLE_FLAG_BOLD)) FT_GlyphSlot_Embolden(slot);
    if ((style & 2) && !(face->style_flags & FT_STYLE_FLAG_ITALIC)) FT_GlyphSlot_Oblique(slot);
    if (FT_Render_Glyph(slot, FT_RENDER_MODE_NORMAL)) return {};
    const auto& mask = slot->bitmap;
    if (!mask.width || !mask.rows) return BlankGlyph(advance);
    GlyphBitmap glyph;
    glyph.width = mask.width;
    glyph.height = mask.rows;
    glyph.advance = advance;
    glyph.bearingX = slot->bitmap_left;
    glyph.bearingY = -slot->bitmap_top;
    glyph.rgba.resize(mask.width * mask.rows * 4, 255);
    for (int y = 0; y < glyph.height; ++y) {
        const auto* row = mask.buffer + y * mask.pitch;
        for (int x = 0; x < glyph.width; ++x)
            glyph.rgba[(y * glyph.width + x) * 4 + 3] = row[x];
    }
    return glyph;
}

} // namespace

std::unique_ptr<IFontRenderer> CreateFontRenderer() {
    return std::make_unique<FreeTypeRenderer>();
}
