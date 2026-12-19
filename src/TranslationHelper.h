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

private:
    static std::map<wxString, wxString> s_translations;
    static wxString s_currentLanguage;
    static void LoadPOFile(const wxString& poFilePath);
};

#endif
