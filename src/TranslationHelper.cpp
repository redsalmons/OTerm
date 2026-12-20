#include "TranslationHelper.h"
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/textfile.h>
#include <wx/uilocale.h>
#include <fstream>
#include <sstream>
#include "SSHManager.h"

std::map<wxString, wxString> TranslationHelper::s_translations;
wxString TranslationHelper::s_currentLanguage = "en";

const std::vector<TranslationHelper::Language>& TranslationHelper::Languages() {
    static const std::vector<Language> languages = {
        {"en", "English"}, {"zh_CN", "简体中文"}, {"zh_TW", "繁體中文"},
        {"fr", "Français"}, {"de", "Deutsch"}, {"ru", "Русский"},
        {"ja", "日本語"}, {"it", "Italiano"}, {"fi", "Suomi"}
    };
    return languages;
}

wxString TranslationHelper::ResolveLanguage(const wxString& language) {
    wxString tag = language;
    if (tag == "system") {
        const auto preferred = wxUILocale::GetPreferredUILanguages();
        tag = preferred.empty() ? wxUILocale::GetSystemLocaleId().GetTag() : preferred.front();
    }
    tag.Replace("_", "-");
    const auto locale = wxLocaleIdent::FromTag(tag);
    const wxString base = locale.GetLanguage().Lower();
    if (base == "zh") {
        const wxString script = locale.GetScript().Lower();
        if (script == "hant") return "zh_TW";
        if (script == "hans") return "zh_CN";
        const wxString region = locale.GetRegion().Upper();
        return region == "TW" || region == "HK" || region == "MO" ? "zh_TW" : "zh_CN";
    }
    for (const auto& supported : Languages()) {
        if (base == supported.code) return base;
    }
    return "en";
}

void TranslationHelper::Load(const wxString& language) {
    s_translations.clear();
    
    wxStandardPaths& stdPaths = wxStandardPaths::Get();
    wxString exePath = stdPaths.GetExecutablePath();
    wxFileName fn(exePath);
    
    wxString localesDir;
    
#ifdef __WXMAC__
    // On macOS, when running from app bundle, look in Resources directory
    if (exePath.Contains(".app/Contents/MacOS/")) {
        // Get the app bundle path
        wxString appPath = exePath.BeforeLast('/').BeforeLast('/').BeforeLast('/');
        localesDir = appPath + "/Contents/Resources/locales";
    } else {
        localesDir = fn.GetPath() + wxFileName::GetPathSeparator() + "locales";
    }
#else
    localesDir = fn.GetPath() + wxFileName::GetPathSeparator() + "locales";
#endif
    
    const wxString prefix = localesDir + wxFileName::GetPathSeparator();
    // English provides the fallback for untranslated entries.
    LoadPOFile(prefix + "en.po");
    const wxString resolved = ResolveLanguage(language);
    s_currentLanguage = resolved;
    if (resolved != "en") LoadPOFile(prefix + resolved + ".po");
}

// PO escape sequences (\n \t \" \\) inside quoted strings must be decoded;
// otherwise msgids containing them never match their C-string literals.
static wxString UnescapePO(const wxString& s) {
    wxString out;
    out.reserve(s.length());
    for (size_t i = 0; i < s.length(); ++i) {
        if (s[i] == '\\' && i + 1 < s.length()) {
            const int c = s[++i].GetValue();
            const int e = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' :
                          c == '"' || c == '\\' ? c : 0;
            out += e ? wxUniChar(e) : s[i];
        } else {
            out += s[i];
        }
    }
    return out;
}

void TranslationHelper::LoadPOFile(const wxString& poFilePath) {
    wxCSConv conv(wxT("UTF-8"));
    wxTextFile file(poFilePath);
    if (!file.Exists()) {
        return;
    }
    
    if (!file.Open(conv)) {
        return;
    }
    
    wxString currentMsgid;
    wxString currentMsgstr;
    bool inMsgid = false;
    bool inMsgstr = false;
    
    for (size_t i = 0; i < file.GetLineCount(); i++) {
        wxString line = file.GetLine(i).Trim();
        
        if (line.StartsWith("msgid ")) {
            // Save previous translation if exists
            if (!currentMsgid.IsEmpty() && !currentMsgstr.IsEmpty()) {
                s_translations[currentMsgid] = currentMsgstr;
            }

            // Start new msgid
            currentMsgid = line.Mid(7).Trim();
            // Remove quotes - more robust method
            if (currentMsgid.StartsWith("\"")) {
                currentMsgid = currentMsgid.Mid(1);
            }
            if (currentMsgid.EndsWith("\"")) {
                currentMsgid = currentMsgid.Left(currentMsgid.Length() - 1);
            }
            currentMsgid = UnescapePO(currentMsgid);
            currentMsgstr.Clear();
            inMsgid = true;
            inMsgstr = false;
        } else if (line.StartsWith("msgstr ")) {
            currentMsgstr = line.Mid(8).Trim();
            // Remove quotes - more robust method
            if (currentMsgstr.StartsWith("\"")) {
                currentMsgstr = currentMsgstr.Mid(1);
            }
            if (currentMsgstr.EndsWith("\"")) {
                currentMsgstr = currentMsgstr.Left(currentMsgstr.Length() - 1);
            }
            currentMsgstr = UnescapePO(currentMsgstr);
            inMsgid = false;
            inMsgstr = true;
        } else if (line.StartsWith("\"") && line.EndsWith("\"")) {
            wxString content = UnescapePO(line.Mid(1, line.Length() - 2));
            if (inMsgid) {
                currentMsgid += content;
            } else if (inMsgstr) {
                currentMsgstr += content;
            }
        } else if (line.IsEmpty()) {
            // Save translation at end of entry
            if (!currentMsgid.IsEmpty() && !currentMsgstr.IsEmpty()) {
                s_translations[currentMsgid] = currentMsgstr;
            }
            currentMsgid.Clear();
            currentMsgstr.Clear();
            inMsgid = false;
            inMsgstr = false;
        }
    }
    
    // Save last translation
    if (!currentMsgid.IsEmpty() && !currentMsgstr.IsEmpty()) {
        s_translations[currentMsgid] = currentMsgstr;
    }
    
    file.Close();
}

wxString TranslationHelper::Translate(const wxString& text) {
    auto it = s_translations.find(text);
    if (it != s_translations.end()) {
        return it->second;
    }
    return text;
}

wxString TranslationHelper::Tr(const wxString& text) {
    return Translate(text);
}
