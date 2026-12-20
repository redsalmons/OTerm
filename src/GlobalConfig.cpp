#include "GlobalConfig.h"
#include "sync/SyncEngine.h"
#include <wx/filename.h>
#include <wx/stdpaths.h>
#ifdef _WIN32
#include <wx/fontenum.h>
#endif
#include <fstream>
#include <nlohmann/json.hpp>
#include <openssl/md5.h>
#include <openssl/sha.h>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <cmath>
#include <algorithm>

using json = nlohmann::json;

std::string GlobalConfig::s_workspacePath;
bool GlobalConfig::s_workspacePathSpecified = false;
std::string GlobalConfig::s_language = "system";
std::string GlobalConfig::s_fontName = "";
int GlobalConfig::s_fontSize = 0;
int GlobalConfig::s_zoomSteps = 0;
std::string GlobalConfig::s_themeName = "ocean-dark";
std::string GlobalConfig::s_masterPassword = "";
std::string GlobalConfig::x7f3a9k2m5p8q1r4 = "";
double GlobalConfig::s_dpiScaleFactor = 1.0;

std::string GlobalConfig::GetWorkspacePath() {
    if (s_workspacePath.empty()) {
        wxStandardPaths& stdPaths = wxStandardPaths::Get();
        
#ifdef __WXMAC__
        // On macOS, use user data directory for app bundles
        wxString exePath = stdPaths.GetExecutablePath();
        if (exePath.Contains(".app/Contents/MacOS/")) {
            // Running from app bundle, use user data directory
            wxString userDataDir = stdPaths.GetUserDataDir();
            s_workspacePath = userDataDir.ToStdString();
        } else {
            // Not running from app bundle, use executable directory
            wxFileName fn(exePath);
            wxFileName workspaceDir(fn.GetPath(), "");
            workspaceDir.RemoveLastDir();
            s_workspacePath = workspaceDir.GetPath().ToStdString();
        }
#elif defined(_WIN32)
        // On Windows, use user data directory for installed applications
        wxString userDataDir = stdPaths.GetUserDataDir();
        s_workspacePath = userDataDir.ToStdString();
#else
        // Other platforms (Linux), use executable directory
        wxString exePath = stdPaths.GetExecutablePath();
        wxFileName fn(exePath);
        wxFileName workspaceDir(fn.GetPath(), "");
        workspaceDir.RemoveLastDir();
        s_workspacePath = workspaceDir.GetPath().ToStdString();
#endif
    }
    return s_workspacePath;
}

void GlobalConfig::SetWorkspacePath(const std::string& path) {
    s_workspacePath = path;
    s_workspacePathSpecified = true;
}

void GlobalConfig::InitializeFromCommandLine(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "-p" && i + 1 < argc) {
            s_workspacePath = argv[i + 1];
            s_workspacePathSpecified = true;
            i++; // Skip the next argument
            break;
        }
    }

    // Load settings after workspace path is set
    LoadSettings();
}

std::string GlobalConfig::GetLogPath() {
    if (s_workspacePathSpecified) {
        // If workspace path is specified, logs go to workspace/logs
        return s_workspacePath + "/logs";
    } else {
        // Otherwise, logs go to user local data directory
        wxStandardPaths& stdPaths = wxStandardPaths::Get();
        return stdPaths.GetUserLocalDataDir().ToStdString();
    }
}

std::string GlobalConfig::GetConfigPath() {
    if (s_workspacePathSpecified) {
        // If workspace path is specified, config goes to workspace/config
        return s_workspacePath + "/config";
    } else {
        // User data directory: ~/Library/Application Support/OceanTerm on
        // macOS, %APPDATA%\OceanTerm on Windows
        wxStandardPaths& stdPaths = wxStandardPaths::Get();
        wxString configDir = stdPaths.GetUserDataDir();
        return configDir.ToStdString();
    }
}

static std::string LegacyConfigPath() {
    wxStandardPaths& stdPaths = wxStandardPaths::Get();
    // Old location: Preferences dir + /OceanTerm
    return stdPaths.GetUserConfigDir().ToStdString() + "/OceanTerm";
}

void GlobalConfig::EnsureConfigMigration() {
    if (s_workspacePathSpecified) return;

    std::string newDir = GetConfigPath();
    std::string oldDir = LegacyConfigPath();
    if (newDir == oldDir) return;

    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(oldDir, ec)) return;

    fs::create_directories(newDir, ec);
    for (const char* name : {"settings.json", "oc.json"}) {
        fs::path dst = fs::path(newDir) / name;
        fs::path src = fs::path(oldDir) / name;
        if (!fs::exists(dst, ec) && fs::exists(src, ec)) {
            fs::copy_file(src, dst, ec);
        }
    }
}

std::string GlobalConfig::GetLanguage() {
    return s_language;
}

void GlobalConfig::SetLanguage(const std::string& language) {
    s_language = language;
}

std::string GlobalConfig::GetFontName() {
    if (s_fontName.empty()) {
#ifdef __APPLE__
        return "Menlo";
#elif defined(_WIN32)
        static const bool hasCascadia = wxFontEnumerator::IsValidFacename("Cascadia Mono");
        return hasCascadia ? "Cascadia Mono" : "Consolas";
#else
        return "DejaVu Sans Mono";
#endif
    }
    return s_fontName;
}

void GlobalConfig::SetFontName(const std::string& fontName) {
    s_fontName = fontName;
}

int GlobalConfig::GetFontSize() {
    if (s_fontSize == 0) {
#ifdef __APPLE__
        return 14;
#else
        return 12;
#endif
    }
    return s_fontSize;
}

void GlobalConfig::SetFontSize(int fontSize) {
    s_fontSize = fontSize;
}

int GlobalConfig::GetEffectiveFontSize() {
    int fontSize = GetFontSize();
    if (fontSize <= 0) fontSize = 12;
    if (s_zoomSteps != 0) {
        fontSize = static_cast<int>(fontSize * std::pow(1.1, s_zoomSteps) + 0.5);
    }
    if (fontSize < 8) fontSize = 8;
    if (fontSize > 72) fontSize = 72;
    return fontSize;
}

void GlobalConfig::AdjustFontZoom(int deltaSteps) {
    s_zoomSteps = std::max(-20, std::min(40, s_zoomSteps + deltaSteps));
}

void GlobalConfig::ResetFontZoom() {
    s_zoomSteps = 0;
}

std::string GlobalConfig::GetMasterPassword() {
    return s_masterPassword;
}

void GlobalConfig::SetMasterPassword(const std::string& password) {
    s_masterPassword = ComputeSHA256(password);
}

bool GlobalConfig::HasMasterPassword() {
    return !s_masterPassword.empty();
}

bool GlobalConfig::VerifyMasterPassword(const std::string& password) {
    if (ComputeSHA256(password) == s_masterPassword) {
        return true;
    }
    // Legacy MD5 hash — upgrade transparently on successful verify
    if (ComputeMD5(password) == s_masterPassword) {
        s_masterPassword = ComputeSHA256(password);
        SaveSettings();
        return true;
    }
    return false;
}

std::string GlobalConfig::GetActiveMasterPassword() {
    return x7f3a9k2m5p8q1r4;
}

void GlobalConfig::SetActiveMasterPassword(const std::string& password) {
    x7f3a9k2m5p8q1r4 = password;
}

std::string GlobalConfig::ComputeMD5(const std::string& input) {
    unsigned char digest[MD5_DIGEST_LENGTH];
    MD5((unsigned char*)input.c_str(), input.size(), digest);

    std::stringstream ss;
    for (int i = 0; i < MD5_DIGEST_LENGTH; i++) {
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)digest[i];
    }
    return ss.str();
}

std::string GlobalConfig::ComputeSHA256(const std::string& input) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256((unsigned char*)input.c_str(), input.size(), digest);

    std::stringstream ss;
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++) {
        ss << std::hex << std::setw(2) << std::setfill('0') << (int)digest[i];
    }
    return ss.str();
}

bool GlobalConfig::WriteFileAtomic(const std::string& path, const std::string& content) {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::path dst(path);
    fs::path tmp = dst;
    tmp += ".tmp";

    {
        std::ofstream file(tmp, std::ios::out | std::ios::binary | std::ios::trunc);
        if (!file.is_open()) return false;
        file.write(content.data(), static_cast<std::streamsize>(content.size()));
        file.flush();
        if (!file.good()) {
            file.close();
            fs::remove(tmp, ec);
            return false;
        }
    }

    fs::rename(tmp, dst, ec);
    if (ec) {
        // rename can fail if the destination exists (Windows) — remove and retry
        fs::remove(dst, ec);
        ec.clear();
        fs::rename(tmp, dst, ec);
        if (ec) {
            fs::remove(tmp, ec);
            return false;
        }
    }
    return true;
}

std::string GlobalConfig::GetSettingsFilePath() {
    std::string configPath = GetConfigPath();
    return configPath + "/settings.json";
}

std::string GlobalConfig::GetThemeName() {
    return s_themeName;
}

void GlobalConfig::SetThemeName(const std::string& themeName) {
    // Reject unknown ids so a stale config can't break lookups.
    for (const auto& t : GetTerminalThemes()) {
        if (t.id == themeName) {
            s_themeName = themeName;
            return;
        }
    }
}

const TerminalTheme& GlobalConfig::GetTheme() {
    return GetTerminalTheme(s_themeName);
}

void GlobalConfig::LoadSettings() {
    EnsureConfigMigration();
    std::string settingsPath = GetSettingsFilePath();
    std::ifstream file(settingsPath);
    
    if (!file.is_open()) {
        // File doesn't exist, use default values
        s_language = "system";
        s_fontName = "";
        s_fontSize = 0;
        return;
    }
    
    try {
        json j;
        file >> j;
        
        if (j.contains("language")) {
            s_language = j["language"].get<std::string>();
        } else {
            s_language = "system"; // Follow the system UI language
        }
        
        if (j.contains("fontName")) {
            s_fontName = j["fontName"].get<std::string>();
        } else {
            s_fontName = ""; // Default to system font
        }
        
        if (j.contains("fontSize")) {
            s_fontSize = j["fontSize"].get<int>();
        } else {
            s_fontSize = 0; // Default to system font size
        }

        if (j.contains("theme")) {
            std::string theme = j["theme"].get<std::string>();
            for (const auto& t : GetTerminalThemes()) {
                if (t.id == theme) {
                    s_themeName = theme;
                    break;
                }
            }
        }

        if (j.contains("masterPassword")) {
            s_masterPassword = j["masterPassword"].get<std::string>();
        } else {
            s_masterPassword = ""; // Default no master password
        }
    } catch (const std::exception& e) {
        // Error parsing JSON, use default values
        s_language = "system";
        s_fontName = "";
        s_fontSize = 0;
    }
}

void GlobalConfig::SaveSettings() {
    std::string settingsPath = GetSettingsFilePath();

    // Ensure directory exists
    std::string configDir = GetConfigPath();
    wxFileName::Mkdir(wxString::FromUTF8(configDir.c_str()), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);

    json j;
    j["language"] = s_language;
    j["fontName"] = s_fontName;
    j["fontSize"] = s_fontSize;
    j["theme"] = s_themeName;
    j["masterPassword"] = s_masterPassword;

    WriteFileAtomic(settingsPath, j.dump(4));
    SyncEngine::Instance().MarkDirty();
}

void GlobalConfig::SetDPIScaleFactor(double scale) {
    s_dpiScaleFactor = scale;
}

double GlobalConfig::GetDPIScaleFactor() {
    if (s_dpiScaleFactor <= 0.0) {
        s_dpiScaleFactor = 1.0;
    }
    return s_dpiScaleFactor;
}

int GlobalConfig::GetTerminalFontSize(double dpiScale) {
#ifdef __APPLE__
    // Cocoa lays out in points; the backing scale is applied by CoreTextRenderer.
    (void)dpiScale;
    return GetEffectiveFontSize();
#else
    // wxFont previously converted points to pixels. Native backends consume
    // device pixels directly; clamp the configured point size before scaling.
    return static_cast<int>(std::round(GetEffectiveFontSize() * (96.0 / 72.0) * dpiScale));
#endif
}
