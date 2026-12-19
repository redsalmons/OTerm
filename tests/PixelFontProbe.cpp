#include "font/IFontRenderer.h"
#include <cassert>
#include <cmath>
#include <iostream>

static bool HasCoverage(const GlyphBitmap& glyph) {
    assert(glyph.width > 0 && glyph.height > 0);
    assert(glyph.rgba.size() == 4u * glyph.width * glyph.height);
    for (size_t i = 3; i < glyph.rgba.size(); i += 4)
        if (glyph.rgba[i] != 0) return true;
    return false;
}

int main() {
#ifdef _WIN32
    const char* family = "Cascadia Mono";
#else
    const char* family = "DejaVu Sans Mono";
#endif
    auto renderer = CreateFontRenderer();
    float firstWidth = 0;
    // 12 points at 100%, 125%, 150%, 200%, then return to the first display.
    for (int pixels : {16, 20, 24, 32, 16}) {
        if (!renderer->Initialize({family, pixels, 1.f})) return 1;
        const auto metrics = renderer->GetFontMetrics();
        if (!firstWidth) firstWidth = metrics.cellWidth;
        assert(firstWidth > 0 && std::abs(metrics.cellWidth - firstWidth * pixels / 16) < 0.1f);
        assert(metrics.baseline > 0 && metrics.baseline < metrics.height);
        assert(metrics.lineHeight >= metrics.height);
        const auto space = renderer->Rasterize(U' ', 0);
        assert(!HasCoverage(space) && space.advance > 0);
        const auto regular = renderer->Rasterize(U'M', 0);
        for (int style = 0; style < 4; ++style) {
            auto cap = renderer->Rasterize(U'M', style);
            assert(HasCoverage(cap) && cap.bearingY < 0);
            if (style) assert(cap.rgba != regular.rgba);
            const auto descender = renderer->Rasterize(U'p', style);
            assert(descender.bearingY + descender.height > 0);
            auto first = renderer->Rasterize(U'中', style);
            auto second = renderer->Rasterize(U'文', style);
            assert(HasCoverage(first) && HasCoverage(second) && first.rgba != second.rgba);
            assert(first.rgba == renderer->Rasterize(U'中', style).rgba);
        }
        std::cout << metrics.cacheKey << " " << pixels << "px: "
                  << metrics.cellWidth << " x " << metrics.lineHeight << '\n';
    }
}
