#include "FontAtlas.h"
#ifdef __APPLE__
#include <OpenGL/gl.h>
#else
#include <GL/gl.h>
#endif
#include <memory>
#include <mutex>
#include <vector>
#include <algorithm>
#include "SSHManager.h"

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif

namespace {

// Share CPU bitmaps between canvases, but not GL textures.
std::mutex s_glyphMutex;
std::unordered_map<std::string, std::unordered_map<char32_t, std::shared_ptr<GlyphBitmap>>> s_glyphCache;
constexpr size_t kGlyphCacheLimitPerFont = 20000;

} // namespace

FontAtlas::FontAtlas()
    : m_textureID(0)
    , m_textureWidth(0)
    , m_textureHeight(0)
    , m_fontSize(0)
    , m_charHeight(0)
    , m_currentTime(0) {
    for (int s = 0; s < 4; ++s) {
        for (int i = 0; i < 128; ++i) {
            m_asciiMetricsCached[s][i] = false;
        }
    }
}

FontAtlas::~FontAtlas() {
    if (m_textureID != 0) {
        glDeleteTextures(1, &m_textureID);
    }
}

bool FontAtlas::InitializeSystemFont(int fontSize, const wxString& fontName, float rasterScale) {
    InitSSHLogFile();
    SSH_LOG("FontAtlas::InitializeSystemFont called with fontSize=" << fontSize << ", fontName='" << fontName << "'");

    m_fontSize = fontSize;
    m_rasterScale = rasterScale;

    m_renderer = CreateFontRenderer();
    if (!m_renderer->Initialize({fontName.ToStdString(wxConvUTF8), fontSize, rasterScale}))
        return false;
    m_metrics = m_renderer->GetFontMetrics();
    m_charHeight = m_metrics.height;
    m_baseline = m_metrics.baseline;

    const std::string faceKey = m_metrics.cacheKey + "#"
        + std::to_string(m_fontSize) + "#" + std::to_string(m_rasterScale);
    for (int s = 0; s < 4; ++s) {
        m_cacheKeys[s] = faceKey + "#" + std::to_string(s);
    }

    SSH_LOG("FontAtlas: Font created successfully, name='" << m_metrics.cacheKey << "', size=" << fontSize << ", charHeight=" << m_charHeight << ", rasterScale=" << m_rasterScale);
    return GenerateTextureAtlas();
}

bool FontAtlas::GenerateTextureAtlas() {
    // Keep the same relative capacity for the four ASCII sets when device
    // scaling takes a Windows/Linux font beyond the 72 pt configuration limit.
    const float atlasScale = std::max(1.f, m_fontSize / 72.f) * m_rasterScale;
    m_textureWidth = m_textureHeight = wxRound(1024 * atlasScale);
    
    SSH_LOG("FontAtlas: Creating empty texture atlas for dynamic loading: " << m_textureWidth << "x" << m_textureHeight);
    
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        SSH_LOG("FontAtlas: OpenGL error before texture creation: " << err);
    }
    
    glGenTextures(1, &m_textureID);
    if (m_textureID == 0) {
        SSH_LOG("FontAtlas: Failed to generate texture ID");
        return false;
    }
    SSH_LOG("FontAtlas: Generated texture ID: " << m_textureID);
    
    glBindTexture(GL_TEXTURE_2D, m_textureID);
    err = glGetError();
    if (err != GL_NO_ERROR) {
        SSH_LOG("FontAtlas: OpenGL error after glBindTexture: " << err);
    }
    
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    err = glGetError();
    if (err != GL_NO_ERROR) {
        SSH_LOG("FontAtlas: OpenGL error after glPixelStorei: " << err);
    }
    
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    err = glGetError();
    if (err != GL_NO_ERROR) {
        SSH_LOG("FontAtlas: OpenGL error after glTexParameteri: " << err);
    }
    
    // Create empty texture with GL_RGBA format
    int totalPixels = m_textureWidth * m_textureHeight * 4;
    unsigned char* emptyData = new unsigned char[totalPixels];
    memset(emptyData, 0, totalPixels);
    
    SSH_LOG("FontAtlas: Calling glTexImage2D with width=" << m_textureWidth << " height=" << m_textureHeight);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, m_textureWidth, m_textureHeight, 
                 0, GL_RGBA, GL_UNSIGNED_BYTE, emptyData);
    
    delete[] emptyData;
    
    err = glGetError();
    if (err != GL_NO_ERROR) {
        SSH_LOG("FontAtlas: OpenGL error creating empty texture: " << err);
        return false;
    }
    
    SSH_LOG("FontAtlas: Empty texture atlas created successfully, ID=" << m_textureID);
    
    // Initialize free space tracking
    m_freeSpaces.clear();
    m_freeSpaces.emplace_back(0, 0, m_textureWidth, m_textureHeight);
    
    // Pre-load ASCII characters for every style variant: rasterize in one
    // pass per style and share the bitmaps process-wide; later atlases only
    // upload from the cache.
    for (int style = 0; style < 4; ++style) {
        std::vector<char32_t> missing;
        {
            std::lock_guard<std::mutex> lock(s_glyphMutex);
            auto& byChar = s_glyphCache[m_cacheKeys[style]];
            for (char32_t c = 32; c <= 126; ++c) {
                if (!byChar.count(c)) missing.push_back(c);
            }
        }
        if (!missing.empty()) {
            auto glyphs = m_renderer->RasterizeBatch(missing, style);
            std::lock_guard<std::mutex> lock(s_glyphMutex);
            auto& byChar = s_glyphCache[m_cacheKeys[style]];
            for (auto& g : glyphs) {
                byChar[g.first] = std::move(g.second);
            }
        }
        for (char32_t c = 32; c <= 126; ++c) {
            std::shared_ptr<GlyphBitmap> gb;
            {
                std::lock_guard<std::mutex> lock(s_glyphMutex);
                auto it = s_glyphCache[m_cacheKeys[style]].find(c);
                if (it != s_glyphCache[m_cacheKeys[style]].end()) gb = it->second;
            }
            if (gb) {
                UploadGlyph(c, style, *gb);
            }
        }
    }
    
    SSH_LOG("FontAtlas: Pre-loaded ASCII characters");
    return true;
}

bool FontAtlas::AddCharToAtlas(char32_t charCode, int style) {
    style &= 3;
    // Check if character already exists
    auto it = m_charMetrics[style].find(charCode);
    if (it != m_charMetrics[style].end()) {
        it->second.last_used = m_currentTime++;
        return true;
    }

    std::shared_ptr<GlyphBitmap> glyph;
    {
        std::lock_guard<std::mutex> lock(s_glyphMutex);
        auto& byChar = s_glyphCache[m_cacheKeys[style]];
        auto git = byChar.find(charCode);
        if (git != byChar.end()) glyph = git->second;
    }
    if (!glyph) {
        glyph = std::make_shared<GlyphBitmap>(m_renderer->Rasterize(charCode, style));
        std::lock_guard<std::mutex> lock(s_glyphMutex);
        auto& byChar = s_glyphCache[m_cacheKeys[style]];
        if (byChar.size() < kGlyphCacheLimitPerFont) {
            byChar[charCode] = glyph;
        }
    }

    return UploadGlyph(charCode, style, *glyph);
}

bool FontAtlas::UploadGlyph(char32_t charCode, int style, const GlyphBitmap& bitmap) {
    const int bitmapWidth = bitmap.width;
    const int bitmapHeight = bitmap.height;
    if (bitmap.rgba.empty()) return false;

    // Find free space in atlas
    int x, y;
    if (!FindFreeSpace(bitmapWidth, bitmapHeight, x, y)) {
        // Reuse an old slot large enough for this glyph's actual ink bounds.
        EvictLRU(bitmapWidth, bitmapHeight);
        if (!FindFreeSpace(bitmapWidth, bitmapHeight, x, y)) {
            SSH_LOG("FontAtlas: Failed to find space for character 0x" << std::hex << static_cast<uint32_t>(charCode) << std::dec);
            return false;
        }
    }

    UpdateTexture(x, y, bitmapWidth, bitmapHeight, bitmap.rgba.data());

    // Store metrics
    CharMetrics metrics;
    metrics.u = static_cast<float>(x) / m_textureWidth;
    metrics.v = static_cast<float>(y) / m_textureHeight;
    metrics.w = static_cast<float>(bitmapWidth) / m_textureWidth;
    metrics.h = static_cast<float>(bitmapHeight) / m_textureHeight;
    metrics.advance = bitmap.advance;
    metrics.bearingX = bitmap.bearingX;
    metrics.bearingY = m_baseline + bitmap.bearingY;
    metrics.actual_width = static_cast<float>(bitmapWidth) / m_rasterScale;
    metrics.actual_height = static_cast<float>(bitmapHeight) / m_rasterScale;
    metrics.last_used = m_currentTime++;
    metrics.tex_x = x;
    metrics.tex_y = y;
    metrics.tex_w = bitmapWidth;
    metrics.tex_h = bitmapHeight;

    m_charMetrics[style & 3][charCode] = metrics;
    return true;
}

bool FontAtlas::FindFreeSpace(int charWidth, int charHeight, int& outX, int& outY) {
    // Cropped glyphs have different heights. An origin alone is insufficient
    // to describe reusable space: a taller/wider glyph could overwrite a neighbour.
    auto best = m_freeSpaces.end();
    for (auto it = m_freeSpaces.begin(); it != m_freeSpaces.end(); ++it) {
        if (it->width >= charWidth && it->height >= charHeight &&
            (best == m_freeSpaces.end() ||
             it->width * it->height < best->width * best->height)) {
            best = it;
        }
    }
    if (best == m_freeSpaces.end()) return false;
    const wxRect free = *best;
    m_freeSpaces.erase(best);
    outX = free.x;
    outY = free.y;
    if (free.width > charWidth)
        m_freeSpaces.emplace_back(free.x + charWidth, free.y,
                                  free.width - charWidth, charHeight);
    if (free.height > charHeight)
        m_freeSpaces.emplace_back(free.x, free.y + charHeight,
                                  free.width, free.height - charHeight);
    return true;
}

void FontAtlas::EvictLRU(int requiredWidth, int requiredHeight) {
    char32_t oldestChar = 0;
    int oldestStyle = 0;
    int oldestTime = m_currentTime;
    
    for (int s = 0; s < 4; ++s) {
        for (const auto& [charCode, metrics] : m_charMetrics[s]) {
            if (metrics.tex_w >= requiredWidth && metrics.tex_h >= requiredHeight &&
                metrics.last_used < oldestTime) {
                oldestTime = metrics.last_used;
                oldestChar = charCode;
                oldestStyle = s;
            }
        }
    }
    
    if (oldestChar != 0) {
        SSH_LOG("FontAtlas: Evicting LRU character 0x" << std::hex << static_cast<uint32_t>(oldestChar) << std::dec);
        const auto& metrics = m_charMetrics[oldestStyle][oldestChar];
        
        int totalPixels = metrics.tex_w * metrics.tex_h * 4;
        unsigned char* clearData = new unsigned char[totalPixels];
        memset(clearData, 0, totalPixels);
        UpdateTexture(metrics.tex_x, metrics.tex_y, metrics.tex_w, metrics.tex_h, clearData);
        delete[] clearData;
        
        m_freeSpaces.emplace_back(metrics.tex_x, metrics.tex_y, metrics.tex_w, metrics.tex_h);
        if (oldestChar < 128) m_asciiMetricsCached[oldestStyle][oldestChar] = false;
        
        m_charMetrics[oldestStyle].erase(oldestChar);
    }
}

void FontAtlas::UpdateTexture(int x, int y, int width, int height, const unsigned char* data) {
    glBindTexture(GL_TEXTURE_2D, m_textureID);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, x, y, width, height, GL_RGBA, GL_UNSIGNED_BYTE, data);
    
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        SSH_LOG("FontAtlas: OpenGL error updating texture: " << err);
    }
}

CharMetrics FontAtlas::GetCharMetrics(char32_t charCode, int style) {
    style &= 3;
    if (charCode < 128) {
        if (m_asciiMetricsCached[style][charCode]) {
            return m_asciiMetrics[style][charCode];
        }
    }

    auto it = m_charMetrics[style].find(charCode);
    if (it != m_charMetrics[style].end()) {
        it->second.last_used = m_currentTime++;
        CharMetrics metrics = it->second;
        if (charCode < 128) {
            m_asciiMetrics[style][charCode] = metrics;
            m_asciiMetricsCached[style][charCode] = true;
        }
        return metrics;
    }
    
    // Character not found, try to add it dynamically
    if (AddCharToAtlas(charCode, style)) {
        it = m_charMetrics[style].find(charCode);
        if (it != m_charMetrics[style].end()) {
            CharMetrics metrics = it->second;
            if (charCode < 128) {
                m_asciiMetrics[style][charCode] = metrics;
                m_asciiMetricsCached[style][charCode] = true;
            }
            return metrics;
        }
    }
    
    // Return default metrics for unknown characters
    CharMetrics defaultMetrics;
    defaultMetrics.u = 0.0f;
    defaultMetrics.v = 0.0f;
    defaultMetrics.w = 0.0f;
    defaultMetrics.h = 0.0f;
    defaultMetrics.advance = static_cast<float>(m_fontSize);
    defaultMetrics.bearingX = 0.0f;
    defaultMetrics.bearingY = static_cast<float>(m_fontSize);
    defaultMetrics.actual_width = static_cast<float>(m_fontSize);
    defaultMetrics.actual_height = static_cast<float>(m_fontSize);
    defaultMetrics.last_used = 0;
    defaultMetrics.tex_x = 0;
    defaultMetrics.tex_y = 0;
    defaultMetrics.tex_w = 0;
    defaultMetrics.tex_h = 0;
    
    return defaultMetrics;
}

unsigned int FontAtlas::GetTextureID() const {
    return m_textureID;
}

int FontAtlas::GetTextureWidth() const {
    return m_textureWidth;
}

int FontAtlas::GetTextureHeight() const {
    return m_textureHeight;
}

int FontAtlas::GetFontSize() const {
    return m_fontSize;
}

int FontAtlas::GetCharHeight() const {
    return m_charHeight;
}
