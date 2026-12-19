#include "font/IFontRenderer.h"
#include <cassert>
#include <cmath>
#include <iostream>

static bool HasInk(const GlyphBitmap& glyph) {
    assert(glyph.rgba.size() == 4u * glyph.width * glyph.height);
    for (size_t i = 3; i < glyph.rgba.size(); i += 4)
        if (glyph.rgba[i]) return true;
    return false;
}

int main() {
    auto renderer = CreateFontRenderer();
    for (int size : {8, 14, 24, 72}) {
        FontMetrics previous{};
        for (float scale : {1.f, 2.f}) {
            if (!renderer->Initialize({"Menlo", size, scale})) return 1;
            const auto metrics = renderer->GetFontMetrics();
            assert(metrics.cellWidth > 0 && metrics.baseline > 0);
            assert(metrics.baseline < metrics.height && metrics.height <= metrics.lineHeight);
            if (scale == 2) {
                assert(previous.cellWidth == metrics.cellWidth);
                assert(previous.lineHeight == metrics.lineHeight);
                assert(previous.baseline == metrics.baseline);
            }
            previous = metrics;

            const auto space = renderer->Rasterize(U' ', 0);
            assert(!HasInk(space) && space.advance == metrics.cellWidth);
            const auto regular = renderer->Rasterize(U'M', 0);
            for (int style = 0; style < 4; ++style) {
                const auto cap = renderer->Rasterize(U'M', style);
                assert(HasInk(cap));
                if (style) assert(cap.rgba != regular.rgba);
                assert(cap.bearingY < 0);
                const auto descender = renderer->Rasterize(U'p', style);
                assert(descender.bearingY + descender.height / scale > 0);
                const auto first = renderer->Rasterize(U'中', style);
                const auto second = renderer->Rasterize(U'文', style);
                assert(HasInk(first) && HasInk(second) && first.rgba != second.rgba);
                assert(HasInk(renderer->Rasterize(U'。', style)));
                assert(HasInk(renderer->Rasterize(U'Я', style)));
            }
            std::cout << metrics.cacheKey << " " << size << "pt @" << scale
                      << "x: " << metrics.cellWidth << " x " << metrics.lineHeight << '\n';
        }
    }
}
