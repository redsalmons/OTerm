#pragma once

#include "FontTypes.h"
#include <algorithm>
#include <cmath>

// Windows and Linux use device pixels for both grid layout and rasterization.
inline FontMetrics PixelMetrics(std::string key, float advance, float ascent,
                                float descent, float lineGap) {
    int height = static_cast<int>(std::ceil(ascent + descent + std::max(lineGap, 0.f)));
    int baseline = static_cast<int>(std::round((height + ascent - descent) / 2));
    return {key, advance, height, baseline, static_cast<int>(std::round(height * 1.10))};
}

inline GlyphBitmap BlankGlyph(float advance) {
    return {1, 1, advance, 0, 0, {255, 255, 255, 0}};
}
