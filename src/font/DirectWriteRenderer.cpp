#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "IFontRenderer.h"
#include "PixelFont.h"
#include <windows.h>
#include <dwrite_2.h>
#include <wrl/client.h>

namespace {

using Microsoft::WRL::ComPtr;
using FontFace = ComPtr<IDWriteFontFace>;

// MapCharacters consumes UTF-16 synchronously, including both halves of a
// supplementary character. The caller owns this source for the entire call.
class CharacterSource final : public IDWriteTextAnalysisSource {
public:
    explicit CharacterSource(UINT32 c) {
        if (c <= 0xffff) {
            m_text[0] = static_cast<WCHAR>(c);
        } else {
            c -= 0x10000;
            m_text[0] = static_cast<WCHAR>(0xd800 + (c >> 10));
            m_text[1] = static_cast<WCHAR>(0xdc00 + (c & 1023));
            length = 2;
        }
    }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (id != __uuidof(IUnknown) && id != __uuidof(IDWriteTextAnalysisSource)) {
            *out = nullptr;
            return E_NOINTERFACE;
        }
        *out = static_cast<IDWriteTextAnalysisSource*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
        return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
    }
    HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 pos, const WCHAR** text, UINT32* n) override {
        *text = pos < length ? m_text + pos : nullptr;
        *n = pos < length ? length - pos : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 pos, const WCHAR** text, UINT32* n) override {
        *text = pos && pos <= length ? m_text : nullptr;
        *n = *text ? pos : 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32 pos, UINT32* n, const WCHAR** name) override {
        *name = L"zh-CN";
        *n = length - pos;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32 pos, UINT32* n,
                                                     IDWriteNumberSubstitution** sub) override {
        *sub = nullptr;
        *n = length - pos;
        return S_OK;
    }
    UINT32 length = 1;
private:
    WCHAR m_text[2]{};
};

DWRITE_FONT_WEIGHT Weight(int style) {
    return style & 1 ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
}

DWRITE_FONT_STYLE Slant(int style) {
    return style & 2 ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
}

FontFace Match(IDWriteFontCollection* fonts, const WCHAR* name, int style) {
    UINT32 index;
    BOOL exists;
    if (FAILED(fonts->FindFamilyName(name, &index, &exists)) || !exists) return {};
    ComPtr<IDWriteFontFamily> family;
    ComPtr<IDWriteFont> font;
    FontFace face;
    if (FAILED(fonts->GetFontFamily(index, &family)) ||
        FAILED(family->GetFirstMatchingFont(Weight(style), DWRITE_FONT_STRETCH_NORMAL,
                                            Slant(style), &font)) ||
        FAILED(font->CreateFontFace(&face))) return {};
    return face;
}

class DirectWriteRenderer final : public IFontRenderer {
public:
    bool Initialize(const FontConfig& config) override;
    FontMetrics GetFontMetrics() const override { return m_metrics; }
    GlyphBitmap Rasterize(char32_t codepoint, int style) override;

private:
    FontFace Resolve(UINT32 c, int style, UINT16& glyph, float& em) const;
    ComPtr<IDWriteFactory2> m_factory;
    ComPtr<IDWriteFontFallback> m_fallback;
    FontFace m_primary[4];
    FontFace m_chinese[4];
    FontMetrics m_metrics{};
    float m_pixels = 0;
};

bool DirectWriteRenderer::Initialize(const FontConfig& config) {
    ComPtr<IDWriteFontCollection> fonts;
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory2),
                                   reinterpret_cast<IUnknown**>(m_factory.ReleaseAndGetAddressOf()))) ||
        FAILED(m_factory->GetSystemFontCollection(&fonts, FALSE)) ||
        FAILED(m_factory->GetSystemFontFallback(&m_fallback))) return false;

    int count = MultiByteToWideChar(CP_UTF8, 0, config.family.c_str(), -1, nullptr, 0);
    std::wstring family(count, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, config.family.c_str(), -1, family.data(), count);
    for (int style = 0; style < 4; ++style) {
        m_primary[style] = Match(fonts.Get(), family.c_str(), style);
        if (!m_primary[style]) m_primary[style] = Match(fonts.Get(), L"Consolas", style);
        if (!m_primary[style]) return false;
        m_chinese[style] = Match(fonts.Get(), L"Microsoft YaHei", style);
    }
    m_pixels = static_cast<float>(config.size);
    DWRITE_FONT_METRICS metrics;
    m_primary[0]->GetMetrics(&metrics);
    const float unit = m_pixels / metrics.designUnitsPerEm;
    const UINT32 samples[] = {'0', 'M', 'i', 'W'};
    UINT16 glyphs[4];
    DWRITE_GLYPH_METRICS sizes[4];
    if (FAILED(m_primary[0]->GetGlyphIndices(samples, 4, glyphs)) ||
        FAILED(m_primary[0]->GetDesignGlyphMetrics(glyphs, 4, sizes, FALSE))) return false;
    float advance = 0;
    for (const auto& size : sizes) advance = std::max(advance, size.advanceWidth * unit);
    m_metrics = PixelMetrics("DirectWrite:" + config.family, advance, metrics.ascent * unit,
                             metrics.descent * unit, metrics.lineGap * unit);
    return advance > 0;
}

FontFace DirectWriteRenderer::Resolve(UINT32 c, int style, UINT16& glyph, float& em) const {
    auto supports = [&](const FontFace& face) {
        return face && SUCCEEDED(face->GetGlyphIndices(&c, 1, &glyph)) && glyph;
    };
    if (supports(m_primary[style])) return m_primary[style];
    if (c >= 0x3000 && c <= 0x9fff && supports(m_chinese[style])) return m_chinese[style];

    CharacterSource source(c);
    ComPtr<IDWriteFont> font;
    UINT32 mapped;
    float scale;
    FontFace face;
    if (SUCCEEDED(m_fallback->MapCharacters(&source, 0, source.length, nullptr, nullptr,
            Weight(style), Slant(style), DWRITE_FONT_STRETCH_NORMAL, &mapped, &font, &scale)) &&
        font && SUCCEEDED(font->CreateFontFace(&face)) && supports(face)) {
        em *= scale;
        return face;
    }
    glyph = 0;
    return m_primary[style];
}

GlyphBitmap DirectWriteRenderer::Rasterize(char32_t codepoint, int style) {
    float em = m_pixels;
    UINT16 id;
    auto face = Resolve(codepoint, style, id, em);
    DWRITE_FONT_METRICS metrics;
    face->GetMetrics(&metrics);
    DWRITE_GLYPH_METRICS size;
    if (FAILED(face->GetDesignGlyphMetrics(&id, 1, &size, FALSE))) return {};
    const float advance = size.advanceWidth * em / metrics.designUnitsPerEm;
    const DWRITE_GLYPH_OFFSET offset{};
    const DWRITE_GLYPH_RUN run{face.Get(), em, 1, &id, &advance, &offset, FALSE, 0};
    ComPtr<IDWriteGlyphRunAnalysis> analysis;
    if (FAILED(m_factory->CreateGlyphRunAnalysis(&run, nullptr, DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
            DWRITE_MEASURING_MODE_NATURAL, DWRITE_GRID_FIT_MODE_DEFAULT,
            DWRITE_TEXT_ANTIALIAS_MODE_GRAYSCALE, 0, 0, &analysis))) return {};

    // DirectWrite 2 also uses the one-channel texture for grayscale antialiasing.
    constexpr auto format = DWRITE_TEXTURE_ALIASED_1x1;
    RECT bounds;
    if (FAILED(analysis->GetAlphaTextureBounds(format, &bounds))) return {};
    if (IsRectEmpty(&bounds)) return BlankGlyph(advance);
    GlyphBitmap result;
    result.width = bounds.right - bounds.left;
    result.height = bounds.bottom - bounds.top;
    result.bearingX = static_cast<float>(bounds.left);
    result.bearingY = static_cast<float>(bounds.top);
    result.advance = advance;
    const UINT32 pixels = result.width * result.height;
    std::vector<BYTE> alpha(pixels);
    if (FAILED(analysis->CreateAlphaTexture(format, &bounds, alpha.data(), pixels))) return {};
    result.rgba.resize(4 * pixels, 255);
    for (UINT32 i = 0; i < pixels; ++i) result.rgba[4 * i + 3] = alpha[i];
    return result;
}

} // namespace

std::unique_ptr<IFontRenderer> CreateFontRenderer() {
    return std::make_unique<DirectWriteRenderer>();
}
