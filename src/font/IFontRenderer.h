#pragma once

#include "FontTypes.h"
#include <memory>
#include <utility>

using GlyphBatch = std::vector<std::pair<char32_t, std::shared_ptr<GlyphBitmap>>>;

class IFontRenderer {
public:
    virtual ~IFontRenderer() = default;
    virtual bool Initialize(const FontConfig& config) = 0;
    virtual FontMetrics GetFontMetrics() const = 0;
    // Style bits match the atlas: bold = 1, italic = 2.
    virtual GlyphBitmap Rasterize(char32_t codepoint, int style) = 0;
    virtual GlyphBatch RasterizeBatch(const std::vector<char32_t>& chars, int style) {
        GlyphBatch batch;
        batch.reserve(chars.size());
        for (auto c : chars)
            batch.emplace_back(c, std::make_shared<GlyphBitmap>(Rasterize(c, style)));
        return batch;
    }
};

// Each build links exactly one platform implementation of the factory.
std::unique_ptr<IFontRenderer> CreateFontRenderer();
