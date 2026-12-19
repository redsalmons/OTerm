#pragma once

#include <string>
#include <vector>

struct FontConfig {
    std::string family;
    int size;
    float rasterScale;
};

struct FontMetrics {
    std::string cacheKey;
    float cellWidth;
    int height;
    int baseline;
    int lineHeight;
};

struct GlyphBitmap {
    int width = 0; // Physical pixels, top row first.
    int height = 0;
    float advance = 0;
    float bearingX = 0;
    float bearingY = 0; // Layout units down from the shared baseline.
    std::vector<unsigned char> rgba;
};
