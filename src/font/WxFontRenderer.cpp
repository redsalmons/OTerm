#include "IFontRenderer.h"
#include <wx/wx.h>
#include <wx/dcmemory.h>
#include <wx/dcgraph.h>
#include <algorithm>

namespace {

wxString CharToWxString(char32_t charCode) {
    if (charCode < 128) {
        return wxString::Format("%c", static_cast<char>(charCode));
    }
    char utf8_buf[5] = {0};
    if (charCode <= 0x7FF) {
        utf8_buf[0] = 0xC0 | ((charCode >> 6) & 0x1F);
        utf8_buf[1] = 0x80 | (charCode & 0x3F);
    } else if (charCode <= 0xFFFF) {
        utf8_buf[0] = 0xE0 | ((charCode >> 12) & 0x0F);
        utf8_buf[1] = 0x80 | ((charCode >> 6) & 0x3F);
        utf8_buf[2] = 0x80 | (charCode & 0x3F);
    } else {
        utf8_buf[0] = 0xF0 | ((charCode >> 18) & 0x07);
        utf8_buf[1] = 0x80 | ((charCode >> 12) & 0x3F);
        utf8_buf[2] = 0x80 | ((charCode >> 6) & 0x3F);
        utf8_buf[3] = 0x80 | (charCode & 0x3F);
    }
    return wxString::FromUTF8(utf8_buf);
}

// Rasterizes glyphs reusing one measurement DC instead of creating two
// DC + bitmap pairs per character.
class GlyphRasterizer {
public:
    GlyphRasterizer(const wxFont& font, int charHeight, int baseline, float rasterScale)
        : m_font(font), m_charHeight(charHeight), m_baseline(baseline),
          m_rasterScale(rasterScale) {
        m_measureBitmap.Create(1, 1, 24);
        m_measureDC.SelectObject(m_measureBitmap);
        m_measureGCDC = new wxGCDC(m_measureDC);
        m_measureGCDC->SetFont(m_font);
    }

    ~GlyphRasterizer() {
        delete m_measureGCDC;
        m_measureDC.SelectObject(wxNullBitmap);
    }

    static void ExtractRGBA(const unsigned char* src, size_t srcStride,
                            unsigned char* dst, int width, int height) {
        for (int y = 0; y < height; ++y) {
            const unsigned char* row = src + y * srcStride;
            unsigned char* d = dst + y * width * 4;
            for (int x = 0; x < width; ++x) {
                unsigned char lum = (unsigned char)((row[x * 3] + row[x * 3 + 1] + row[x * 3 + 2]) / 3);
                // Straight alpha: GL_SRC_ALPHA applies coverage exactly once.
                d[x * 4 + 0] = 255;
                d[x * 4 + 1] = 255;
                d[x * 4 + 2] = 255;
                d[x * 4 + 3] = lum;
            }
        }
    }

    GlyphBitmap Rasterize(const wxString& text) {
        auto glyphs = RasterizeBatch({{0, text}});
        return glyphs.empty() ? GlyphBitmap{} : std::move(*glyphs.front().second);
    }

    // Rasterize many characters in one bitmap + DC pass; returns entries in
    // the same order. On failure fewer (or zero) entries may come back.
    std::vector<std::pair<char32_t, std::shared_ptr<GlyphBitmap>>> RasterizeBatch(
            const std::vector<std::pair<char32_t, wxString>>& chars) {
        // Text extents describe advances, not ink bounds. Reserve one line
        // height around each run for overhangs, then keep only its visible ink.
        const int padding = m_charHeight;
        struct Slot { int w, h, x, advance, top, drawY; };
        std::vector<Slot> slots(chars.size());
        int totalW = 0;
        int totalH = 0;
        for (size_t i = 0; i < chars.size(); ++i) {
            int width, height, descent;
            m_measureGCDC->GetTextExtent(chars[i].second, &width, &height, &descent);
            const int textTop = m_baseline - (height - descent);
            const int top = std::min(0, textTop) - padding;
            const int bottom = std::max(m_charHeight, m_baseline + descent) + padding;
            slots[i] = {width + 2 * padding, bottom - top, totalW,
                        width, top, textTop - top};
            totalW += slots[i].w;
            totalH = std::max(totalH, slots[i].h);
        }
        if (chars.empty()) return {};

        wxBitmap bitmap;
        bitmap.CreateWithLogicalSize(totalW, totalH, m_rasterScale, 32);
        wxMemoryDC memDC(bitmap);
        memDC.SetBackground(wxBrush(wxColour(0, 0, 0)));
        memDC.Clear();
        {
            wxGCDC dc(memDC);
            dc.SetFont(m_font);
            dc.SetTextForeground(wxColour(255, 255, 255));
            for (size_t i = 0; i < chars.size(); ++i) {
                dc.DrawText(chars[i].second, slots[i].x + padding, slots[i].drawY);
            }
        }
        memDC.SelectObject(wxNullBitmap);

        std::vector<std::pair<char32_t, std::shared_ptr<GlyphBitmap>>> out;
        wxImage image = bitmap.ConvertToImage();
        if (!image.IsOk()) return out;
        const unsigned char* rgb = image.GetData();
        for (size_t i = 0; i < chars.size(); ++i) {
            auto gb = std::make_shared<GlyphBitmap>();
            const int pixelX = wxRound(slots[i].x * m_rasterScale);
            const int pixelW = wxRound((slots[i].x + slots[i].w) * m_rasterScale) - pixelX;
            const int pixelH = wxRound(slots[i].h * m_rasterScale);
            int left = pixelW, top = pixelH, right = -1, bottom = -1;
            for (int y = 0; y < pixelH; ++y) {
                for (int x = 0; x < pixelW; ++x) {
                    const auto* p = rgb + ((size_t)y * image.GetWidth() + pixelX + x) * 3;
                    if ((p[0] + p[1] + p[2]) / 3 == 0) continue;
                    left = std::min(left, x);
                    right = std::max(right, x);
                    top = std::min(top, y);
                    bottom = std::max(bottom, y);
                }
            }
            gb->advance = slots[i].advance;
            if (right < left) { // Space or another glyph without visible ink
                gb->width = gb->height = 1;
                gb->rgba = {255, 255, 255, 0};
                out.emplace_back(chars[i].first, gb);
                continue;
            }
            gb->width = right - left + 1;
            gb->height = bottom - top + 1;
            gb->bearingX = left / m_rasterScale - padding;
            gb->bearingY = slots[i].top + top / m_rasterScale - m_baseline;
            gb->rgba.resize(gb->width * gb->height * 4);
            ExtractRGBA(rgb + ((size_t)top * image.GetWidth() + pixelX + left) * 3,
                        (size_t)image.GetWidth() * 3,
                        gb->rgba.data(), gb->width, gb->height);
            out.emplace_back(chars[i].first, gb);
        }
        return out;
    }

private:
    wxFont m_font;
    int m_charHeight;
    int m_baseline;
    float m_rasterScale;
    wxBitmap m_measureBitmap;
    wxMemoryDC m_measureDC;
    wxGCDC* m_measureGCDC;
};

class WxFontRenderer final : public IFontRenderer {
public:
    bool Initialize(const FontConfig& config) override;
    FontMetrics GetFontMetrics() const override { return m_metrics; }

    GlyphBitmap Rasterize(char32_t codepoint, int style) override {
        GlyphRasterizer rasterizer(m_fonts[style], m_charHeight, m_baseline, m_rasterScale);
        return rasterizer.Rasterize(CharToWxString(codepoint));
    }

    GlyphBatch RasterizeBatch(const std::vector<char32_t>& chars, int style) override {
        std::vector<std::pair<char32_t, wxString>> text;
        for (auto c : chars) text.emplace_back(c, CharToWxString(c));
        GlyphRasterizer rasterizer(m_fonts[style], m_charHeight, m_baseline, m_rasterScale);
        return rasterizer.RasterizeBatch(text);
    }

private:
    FontMetrics m_metrics{};
    wxFont m_fonts[4];
    float m_rasterScale = 1;
    int m_charHeight = 0;
    int m_baseline = 0;
};

bool WxFontRenderer::Initialize(const FontConfig& config) {
    const int fontSize = config.size;
    const wxString fontName = wxString::FromUTF8(config.family.c_str());
    m_rasterScale = config.rasterScale;
    // Create the four style variants up front: index = bold | italic<<1,
    // matching the style bits used by CellInstance::attrs.
    for (int s = 0; s < 4; ++s) {
        const auto fstyle = (s & 2) ? wxFONTSTYLE_ITALIC : wxFONTSTYLE_NORMAL;
        const auto fweight = (s & 1) ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL;
        if (fontName.IsEmpty()) {
            m_fonts[s] = wxFont(fontSize, wxFONTFAMILY_MODERN, fstyle, fweight);
        } else {
            m_fonts[s] = wxFont(fontSize, wxFONTFAMILY_MODERN, fstyle, fweight, false, fontName);
        }
        if (!m_fonts[s].IsOk()) {
            m_fonts[s] = wxFont(fontSize, wxFONTFAMILY_MODERN, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
        }
    }
    if (!m_fonts[0].IsOk()) {
        return false;
    }

    // Calculate actual character height including descenders
    // Use a temporary DC to get font metrics
    wxBitmap tempBitmap(1, 1, 24);
    wxMemoryDC tempDC(tempBitmap);
    wxGCDC gcdc(tempDC); // Use GCDC for accurate font metrics
    gcdc.SetFont(m_fonts[0]);

    // Get text extent for a string containing ascenders and descenders
    wxString testChar = "Mg|jpqy_";
    int textWidth, textHeight, descent;
    gcdc.GetTextExtent(testChar, &textWidth, &textHeight, &descent);

    // Use the actual character height including descenders
    m_charHeight = textHeight;
    m_baseline = textHeight - descent;

#ifdef _WIN32
    // On Windows, add padding to character height to provide space for underline rendering
    m_charHeight += 4;
#endif

    gcdc.GetTextExtent("W", &textWidth, &textHeight);
    tempDC.SelectObject(wxNullBitmap);

    // Ensure minimum height
    if (m_charHeight < fontSize) {
        m_charHeight = fontSize;
    }

    m_metrics = {"wx:" + m_fonts[0].GetFaceName().ToStdString(),
                 static_cast<float>(std::max(6, textWidth)), m_charHeight, m_baseline,
                 m_charHeight + std::max(1, m_charHeight / 6)};
    return true;
}

} // namespace

std::unique_ptr<IFontRenderer> CreateFontRenderer() {
    return std::make_unique<WxFontRenderer>();
}
