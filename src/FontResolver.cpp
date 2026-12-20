#include "FontResolver.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <vector>

#ifdef HAVE_FREETYPE
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#endif

#ifdef __APPLE__
#include <CoreFoundation/CoreFoundation.h>
#include <CoreText/CoreText.h>
#endif

#ifdef _WIN32
#include <windows.h>
#endif

#ifdef HAVE_FONTCONFIG
#include <fontconfig/fontconfig.h>
#endif

namespace {

std::string ToLower(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ContainsCI(const std::string& haystack, const std::string& needle) {
    return ToLower(haystack).find(ToLower(needle)) != std::string::npos;
}

#ifdef HAVE_FREETYPE

FT_Library GetFTLibrary() {
    static FT_Library library = nullptr;
    static bool initialized = false;
    if (!initialized) {
        initialized = true;
        FT_Init_FreeType(&library);
    }
    return library;
}

std::string Utf16BeToUtf8(const unsigned char* data, size_t length) {
    std::string out;
    for (size_t i = 0; i + 1 < length; i += 2) {
        unsigned int cp = (data[i] << 8) | data[i + 1];
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

// Reads one name-table record. nameID: 1 family, 2 subfamily, 4 full name,
// 16/17 typographic family/subfamily. Prefers Windows/Unicode-platform
// (UTF-16BE) records, falls back to Macintosh Roman records.
std::string FaceNameString(FT_Face face, unsigned short nameID) {
    TT_NameTable nameTable = static_cast<TT_NameTable>(FT_Get_Sfnt_Table(face, FT_SFNT_NAME));
    if (!nameTable) return "";

    const unsigned char* table = reinterpret_cast<const unsigned char*>(nameTable);
    std::string romanFallback;
    for (unsigned int i = 0; i < nameTable->count; ++i) {
        const unsigned char* rec = nameTable->names + i * 12;
        unsigned short platformID = (rec[0] << 8) | rec[1];
        unsigned short nameIDRec = (rec[6] << 8) | rec[7];
        unsigned short length = (rec[8] << 8) | rec[9];
        unsigned short offset = (rec[10] << 8) | rec[11];
        if (nameIDRec != nameID || length == 0 || length > 4096) continue;
        const unsigned char* str = table + nameTable->storageOffset + offset;
        if (platformID == 3 || platformID == 0) {
            return Utf16BeToUtf8(str, length);
        }
        if (platformID == 1 && romanFallback.empty()) {
            romanFallback.assign(reinterpret_cast<const char*>(str), length);
        }
    }
    return romanFallback;
}

// Picks the face inside a font file whose subfamily matches the requested
// style. When no face carries the wanted attributes, embolden/oblique are
// flagged so the caller can synthesize them.
int PickFaceIndex(const std::string& path, bool wantBold, bool wantItalic,
                  const std::string& familyHint,
                  bool& embolden, bool& oblique) {
    FT_Library library = GetFTLibrary();
    embolden = wantBold;
    oblique = wantItalic;
    if (!library || path.empty()) return 0;

    int bestIndex = 0;
    int bestScore = -1;
    for (int i = 0; i < 64; ++i) {
        FT_Face face = nullptr;
        if (FT_New_Face(library, path.c_str(), i, &face) != 0 || !face) break;

        std::string subfamily = FaceNameString(face, TT_NAME_ID_TYPOSUBFAMILY);
        if (subfamily.empty()) subfamily = FaceNameString(face, TT_NAME_ID_SUBFAMILY);
        if (subfamily.empty()) subfamily = FaceNameString(face, TT_NAME_ID_FULL_NAME);
        const bool hasBold = ContainsCI(subfamily, "bold");
        const bool hasItalic = ContainsCI(subfamily, "italic") ||
                               ContainsCI(subfamily, "oblique");

        std::string fullName = FaceNameString(face, TT_NAME_ID_FULL_NAME);
        if (fullName.empty()) fullName = FaceNameString(face, TT_NAME_ID_FONT_FAMILY);
        int score = ((hasBold == wantBold) ? 2 : 0) + ((hasItalic == wantItalic) ? 1 : 0);
        if (!familyHint.empty() && ContainsCI(fullName, familyHint)) score += 4;

        if (score > bestScore) {
            bestScore = score;
            bestIndex = i;
            embolden = wantBold && !hasBold;
            oblique = wantItalic && !hasItalic;
        }
        FT_Done_Face(face);
    }
    return bestIndex;
}

#endif // HAVE_FREETYPE

// ---------------------------------------------------------------- platform --

#ifdef __APPLE__

static std::string PathFromCTFont(CTFontRef font) {
    CFURLRef url = static_cast<CFURLRef>(CTFontCopyAttribute(font, kCTFontURLAttribute));
    if (!url) return "";
    CFStringRef path = CFURLCopyFileSystemPath(url, kCFURLPOSIXPathStyle);
    CFRelease(url);
    if (!path) return "";
    char buf[1024];
    std::string result;
    if (CFStringGetCString(path, buf, sizeof(buf), kCFStringEncodingUTF8)) result = buf;
    CFRelease(path);
    return result;
}

static bool ResolveStyleMac(const wxString& family, bool bold, bool italic,
                            std::string& path) {
    const std::string familyUtf8 = family.ToStdString();
    CFStringRef cfName = CFStringCreateWithCString(kCFAllocatorDefault,
        familyUtf8.c_str(), kCFStringEncodingUTF8);
    if (!cfName) return false;
    CTFontRef base = CTFontCreateWithName(cfName, 12.0, nullptr);
    CFRelease(cfName);
    if (!base) return false;

    // CTFont silently falls back for unknown names; verify the family matched.
    CFStringRef actualFamily = static_cast<CFStringRef>(
        CTFontCopyAttribute(base, kCTFontFamilyNameAttribute));
    char actualBuf[256] = {0};
    const bool nameMatches = actualFamily &&
        CFStringGetCString(actualFamily, actualBuf, sizeof(actualBuf), kCFStringEncodingUTF8) &&
        ContainsCI(actualBuf, familyUtf8);
    if (actualFamily) CFRelease(actualFamily);
    if (!nameMatches) {
        CFRelease(base);
        return false;
    }

    CTFontSymbolicTraits traits = 0;
    if (bold) traits |= kCTFontBoldTrait;
    if (italic) traits |= kCTFontItalicTrait;
    CTFontRef styled = traits
        ? CTFontCreateCopyWithSymbolicTraits(base, 0, traits)
        : static_cast<CTFontRef>(CFRetain(base));
    CFRelease(base);
    if (!styled) return false;
    path = PathFromCTFont(styled);
    CFRelease(styled);
    return !path.empty();
}

#elif defined(_WIN32)

static bool FileExistsA(const std::string& path) {
    return !path.empty() && GetFileAttributesA(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static bool RegistryFontData(HKEY hive, const std::string& valueName,
                             std::string& data) {
    HKEY key = nullptr;
    if (RegOpenKeyExA(hive, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion\\Fonts",
                      0, KEY_READ, &key) != ERROR_SUCCESS) return false;
    char buf[512];
    DWORD size = sizeof(buf);
    DWORD type = 0;
    LONG rc = RegQueryValueExA(key, valueName.c_str(), nullptr, &type,
                               reinterpret_cast<BYTE*>(buf), &size);
    RegCloseKey(key);
    buf[sizeof(buf) - 1] = '\0';
    if (rc != ERROR_SUCCESS || type != REG_SZ) return false;
    data.assign(buf);
    return true;
}

static bool ResolveFontFile(const std::string& data, std::string& path) {
    if (data.find('\\') != std::string::npos || data.find(':') != std::string::npos) {
        if (FileExistsA(data)) { path = data; return true; }
        char expanded[1024];
        if (ExpandEnvironmentStringsA(data.c_str(), expanded, sizeof(expanded)) &&
            FileExistsA(expanded)) { path = expanded; return true; }
        return false;
    }
    if (FileExistsA("C:\\Windows\\Fonts\\" + data)) {
        path = "C:\\Windows\\Fonts\\" + data;
        return true;
    }
    char userDir[MAX_PATH];
    DWORD n = GetEnvironmentVariableA("LOCALAPPDATA", userDir, MAX_PATH);
    if (n > 0 && n < MAX_PATH) {
        const std::string userPath =
            std::string(userDir) + "\\Microsoft\\Windows\\Fonts\\" + data;
        if (FileExistsA(userPath)) { path = userPath; return true; }
    }
    return false;
}

static bool FindRegistryFont(const std::string& familyName, std::string& path) {
    static const char* suffixes[] = {" (TrueType)", " (OpenType)", ""};
    for (const char* suffix : suffixes) {
        for (HKEY hive : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
            std::string data;
            if (RegistryFontData(hive, familyName + suffix, data) &&
                ResolveFontFile(data, path)) return true;
        }
    }
    return false;
}

static bool ResolveStyleWin(const wxString& family, bool bold, bool italic,
                            std::string& path) {
    const std::string name = family.ToStdString();
    std::vector<std::string> candidates;
    if (bold && italic) {
        candidates = {name + " Bold Italic", name + " Bold Oblique"};
    } else if (bold) {
        candidates = {name + " Bold"};
    } else if (italic) {
        candidates = {name + " Italic", name + " Oblique"};
    }
    candidates.push_back(name);
    for (const auto& candidate : candidates) {
        if (FindRegistryFont(candidate, path)) return true;
    }
    return false;
}

#elif defined(HAVE_FONTCONFIG)

static bool ResolveStyleFc(const wxString& family, bool bold, bool italic,
                           std::string& path, int& faceIndex) {
    const std::string name = family.ToStdString();
    FcPattern* pat = FcPatternBuild(FC_FAMILY, FcTypeString,
                                    reinterpret_cast<const FcChar8*>(name.c_str()), nullptr);
    if (!pat) return false;
    FcPatternAddInteger(pat, FC_WEIGHT,
                        bold ? FC_WEIGHT_BOLD : FC_WEIGHT_NORMAL);
    FcPatternAddInteger(pat, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);
    FcResult result = FcResultMatchNothing;
    FcPattern* match = FcFontMatch(nullptr, pat, &result);
    FcPatternDestroy(pat);
    if (!match || result != FcResultMatch) {
        if (match) FcPatternDestroy(match);
        return false;
    }
    FcChar8* file = nullptr;
    if (FcPatternGetString(match, FC_FILE, 0, &file) != FcResultMatch || !file) {
        FcPatternDestroy(match);
        return false;
    }
    path = reinterpret_cast<const char*>(file);
    faceIndex = 0;
    int index = 0;
    if (FcPatternGetInteger(match, FC_INDEX, 0, &index) == FcResultMatch) faceIndex = index;
    FcPatternDestroy(match);
    return true;
}

#endif

} // namespace

bool ResolveTerminalFont(const wxString& familyName, FontFaceRef faces[4]) {
#if defined(HAVE_FREETYPE) && (defined(__APPLE__) || defined(_WIN32) || defined(HAVE_FONTCONFIG))
    if (familyName.empty()) return false;

    for (int style = 0; style < 4; ++style) {
        const bool bold = (style & 1) != 0;
        const bool italic = (style & 2) != 0;
        std::string path;
        int fcIndex = 0;
        bool resolved = false;

#if defined(__APPLE__)
        resolved = ResolveStyleMac(familyName, bold, italic, path);
#elif defined(_WIN32)
        resolved = ResolveStyleWin(familyName, bold, italic, path);
#elif defined(HAVE_FONTCONFIG)
        resolved = ResolveStyleFc(familyName, bold, italic, path, fcIndex);
#endif
        if (!resolved || path.empty()) return false;

        faces[style].path = path;
        faces[style].faceIndex = PickFaceIndex(path, bold, italic,
                                               familyName.ToStdString(),
                                               faces[style].embolden, faces[style].oblique);
        // fontconfig's index reflects the styled face it matched; prefer it
        // when the name-table picker had no style signal to go on.
        if (fcIndex > 0) faces[style].faceIndex = fcIndex;
    }
    return true;
#else
    (void)familyName;
    (void)faces;
    return false;
#endif
}
