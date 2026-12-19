#include "IFontRenderer.h"
#import <AppKit/AppKit.h>
#import <CoreText/CoreText.h>
#include <algorithm>
#include <cmath>

namespace {

NSFont* WithStyle(NSFont* base, int style) {
    if (!style || !base) return base;
    CTFontSymbolicTraits traits = 0;
    if (style & 1) traits |= kCTFontBoldTrait;
    if (style & 2) traits |= kCTFontItalicTrait;
    NSFont* variant = CFBridgingRelease(CTFontCreateCopyWithSymbolicTraits(
        (__bridge CTFontRef)base, 0, nullptr, traits, kCTFontBoldTrait | kCTFontItalicTrait));
    return variant ?: base;
}

CGFloat Advance(CTFontRef font, CGGlyph glyph) {
    return CTFontGetAdvancesForGlyphs(font, kCTFontOrientationHorizontal, &glyph, nullptr, 1);
}

class CoreTextRenderer final : public IFontRenderer {
public:
    bool Initialize(const FontConfig& config) override;
    FontMetrics GetFontMetrics() const override { return m_metrics; }
    GlyphBitmap Rasterize(char32_t codepoint, int style) override;

private:
    NSFont* Resolve(char32_t codepoint, int style, CGGlyph& glyph) const;
    NSFont* m_fonts[4] = {};
    NSFont* m_chinese[4] = {};
    FontMetrics m_metrics{};
    float m_scale = 1;
};

bool CoreTextRenderer::Initialize(const FontConfig& config) {
    m_scale = config.rasterScale;
    NSString* name = [NSString stringWithUTF8String:config.family.c_str()];
    NSFont* base = [NSFont fontWithName:name size:config.size];
    if (!base) {
        base = [[NSFontManager sharedFontManager] fontWithFamily:name traits:0 weight:5 size:config.size];
    }
    if (!base) base = [NSFont monospacedSystemFontOfSize:config.size weight:NSFontWeightRegular];
    NSFont* chinese = [NSFont fontWithName:@"PingFangSC-Regular" size:config.size];
    for (int style = 0; style < 4; ++style) {
        m_fonts[style] = WithStyle(base, style);
        m_chinese[style] = WithStyle(chinese, style & 1);
    }

    CTFontRef font = (__bridge CTFontRef)base;
    CGFloat advance = 0;
    for (char32_t sample : U"0MiW") {
        if (!sample) break;
        CGGlyph glyph;
        NSFont* face = Resolve(sample, 0, glyph);
        advance = std::max(advance, Advance((__bridge CTFontRef)face, glyph));
    }

    const CGFloat ascent = CTFontGetAscent(font);
    const CGFloat descent = CTFontGetDescent(font);
    m_metrics.cacheKey = std::string("CoreText:") + base.fontName.UTF8String;
    m_metrics.cellWidth = advance;
    m_metrics.height = std::ceil(ascent + descent + CTFontGetLeading(font));
    m_metrics.baseline = std::round((m_metrics.height + ascent - descent) / 2);
    m_metrics.lineHeight = std::round(m_metrics.height * 1.10);
    return true;
}

NSFont* CoreTextRenderer::Resolve(char32_t codepoint, int style, CGGlyph& glyph) const {
    UniChar chars[2];
    const CFIndex count = CFStringGetSurrogatePairForLongCharacter(codepoint, chars) ? 2 : 1;
    if (count == 1) chars[0] = static_cast<UniChar>(codepoint);
    auto lookup = [&](NSFont* face) {
        CGGlyph ids[2] = {};
        CTFontGetGlyphsForCharacters((__bridge CTFontRef)face, chars, ids, count);
        glyph = ids[0];
        return glyph != 0;
    };

    NSFont* primary = m_fonts[style];
    if (lookup(primary)) return primary;
    const bool ideograph = (codepoint >= 0x3400 && codepoint <= 0x9fff) ||
                           (codepoint >= 0x20000 && codepoint <= 0x323af);
    if (ideograph && m_chinese[style] && lookup(m_chinese[style])) return m_chinese[style];

    NSString* text = [NSString stringWithCharacters:chars length:count];
    NSFont* fallback = CFBridgingRelease(CTFontCreateForString(
        (__bridge CTFontRef)primary, (__bridge CFStringRef)text, CFRangeMake(0, count)));
    if (fallback && lookup(fallback)) return fallback;
    return primary; // Glyph zero is the font's missing-character symbol.
}

GlyphBitmap CoreTextRenderer::Rasterize(char32_t codepoint, int style) {
    @autoreleasepool {
        CGGlyph glyph;
        __attribute__((objc_precise_lifetime)) NSFont* face = Resolve(codepoint, style, glyph);
        CTFontRef font = (__bridge CTFontRef)face;
        GlyphBitmap bitmap;
        bitmap.advance = Advance(font, glyph);
        CGRect bounds = CTFontGetBoundingRectsForGlyphs(
            font, kCTFontOrientationHorizontal, &glyph, nullptr, 1);
        if (CGRectIsEmpty(bounds)) {
            bitmap.width = bitmap.height = 1;
            bitmap.rgba = {255, 255, 255, 0};
            return bitmap;
        }

        // CoreText measures up from the baseline. Bitmap row zero is the top.
        const int left = std::floor(CGRectGetMinX(bounds) * m_scale);
        const int bottom = std::floor(CGRectGetMinY(bounds) * m_scale);
        const int top = std::ceil(CGRectGetMaxY(bounds) * m_scale);
        bitmap.width = std::ceil(CGRectGetMaxX(bounds) * m_scale) - left;
        bitmap.height = top - bottom;
        bitmap.bearingX = left / m_scale;
        bitmap.bearingY = -top / m_scale;
        std::vector<unsigned char> alpha(bitmap.width * bitmap.height);
        CGContextRef ctx = CGBitmapContextCreate(alpha.data(), bitmap.width, bitmap.height,
                                                 8, bitmap.width, nullptr, kCGImageAlphaOnly);
        if (!ctx) return {};
        CGContextSetShouldAntialias(ctx, true);
        CGContextSetShouldSmoothFonts(ctx, false);
        CGContextTranslateCTM(ctx, -left, -bottom);
        CGContextScaleCTM(ctx, m_scale, m_scale);
        const CGPoint origin = CGPointZero;
        CTFontDrawGlyphs(font, &glyph, &origin, 1, ctx);
        CGContextRelease(ctx);

        bitmap.rgba.resize(alpha.size() * 4, 255);
        for (size_t i = 0; i < alpha.size(); ++i)
            bitmap.rgba[4 * i + 3] = alpha[i];
        return bitmap;
    }
}

} // namespace

std::unique_ptr<IFontRenderer> CreateFontRenderer() {
    return std::make_unique<CoreTextRenderer>();
}
