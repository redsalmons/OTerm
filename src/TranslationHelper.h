#ifndef TRANSLATIONHELPER_H
#define TRANSLATIONHELPER_H

#include <wx/wx.h>
#include <map>
#include <string>
#include <vector>

class TranslationHelper {
public:
    struct Language {
        const char* code;
        const char* nativeName;
    };
    static const std::vector<Language>& Languages();
    static wxString ResolveLanguage(const wxString& language);
    static wxString CurrentLanguage() { return s_currentLanguage; }
    static void Load(const wxString& language);
    static wxString Translate(const wxString& text);
    static wxString Tr(const wxString& text);
    // Source literals are UTF-8; the implicit const char*/std::string ->
    // wxString conversion would decode them in the system codepage (GBK
    // on Chinese Windows), mangling both the msgid lookup and the text.
    static wxString Tr(const char* text) { return Translate(wxString::FromUTF8(text)); }
    static wxString Tr(const std::string& text) { return Translate(wxString::FromUTF8(text)); }

private:
    static std::map<wxString, wxString> s_translations;
    static wxString s_currentLanguage;
    static void LoadPOFile(const wxString& poFilePath);
};

#endif
