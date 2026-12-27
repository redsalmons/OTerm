#include "SystemProxyDetector.h"
#include <mutex>
#include <chrono>

#if defined(__APPLE__)
#include <SystemConfiguration/SystemConfiguration.h>
#elif defined(_WIN32)
#include <wx/msw/wrapwin.h>
#include <wx/string.h>
#include <wx/arrstr.h>
#else
#include <cstdlib>
#endif

namespace {
std::mutex s_mutex;
std::string s_cachedProxy;
std::chrono::steady_clock::time_point s_lastQueryTime;
constexpr auto kCacheTtl = std::chrono::seconds(5);
}

std::string SystemProxyDetector::GetProxyForUrl(const std::string& targetUrl) {
    (void)targetUrl;
    std::lock_guard<std::mutex> lock(s_mutex);
    const auto now = std::chrono::steady_clock::now();
    if (s_lastQueryTime.time_since_epoch().count() > 0 &&
        (now - s_lastQueryTime) < kCacheTtl) {
        return s_cachedProxy;
    }
    s_cachedProxy = QuerySystemProxy();
    s_lastQueryTime = now;
    return s_cachedProxy;
}

std::string SystemProxyDetector::QuerySystemProxy() {
#if defined(__APPLE__)
    return QueryMacProxy();
#elif defined(_WIN32)
    return QueryWindowsProxy();
#else
    return QueryLinuxProxy();
#endif
}

#if defined(__APPLE__)
std::string SystemProxyDetector::QueryMacProxy() {
    const auto store = SCDynamicStoreCopyProxies(nullptr);
    if (!store) return {};

    const auto isEnabled = [&store](CFStringRef key) {
        int value = 0;
        if (auto ref = static_cast<CFNumberRef>(CFDictionaryGetValue(store, key))) {
            CFNumberGetValue(ref, kCFNumberIntType, &value);
        }
        return value != 0;
    };

    const auto extractHostPort = [&store](CFStringRef hKey, CFStringRef pKey, std::string& hostOut, int& portOut) -> bool {
        auto host = static_cast<CFStringRef>(CFDictionaryGetValue(store, hKey));
        auto portRef = static_cast<CFNumberRef>(CFDictionaryGetValue(store, pKey));
        char name[256];
        int port = 0;
        if (host && portRef &&
            CFStringGetCString(host, name, sizeof(name), kCFStringEncodingUTF8) &&
            CFNumberGetValue(portRef, kCFNumberIntType, &port) && port > 0) {
            hostOut = name;
            portOut = port;
            return true;
        }
        return false;
    };

    std::string host;
    int port = 0;
    std::string result;

    if (isEnabled(kSCPropNetProxiesHTTPSEnable) &&
        extractHostPort(kSCPropNetProxiesHTTPSProxy, kSCPropNetProxiesHTTPSPort, host, port)) {
        result = "http://" + host + ":" + std::to_string(port);
    } else if (isEnabled(kSCPropNetProxiesHTTPEnable) &&
               extractHostPort(kSCPropNetProxiesHTTPProxy, kSCPropNetProxiesHTTPPort, host, port)) {
        result = "http://" + host + ":" + std::to_string(port);
    } else if (isEnabled(kSCPropNetProxiesSOCKSEnable) &&
               extractHostPort(kSCPropNetProxiesSOCKSProxy, kSCPropNetProxiesSOCKSPort, host, port)) {
        result = "socks5h://" + host + ":" + std::to_string(port);
    }

    CFRelease(store);
    return result;
}
#endif

#if defined(_WIN32)
std::string SystemProxyDetector::ParseWindowsProxyString(const std::wstring& rawServer) {
    wxString raw(rawServer.c_str());
    if (!raw.Contains('=')) {
        return raw.utf8_str().data();
    }

    wxString httpsProxy;
    wxString httpProxy;
    wxString socksProxy;

    wxArrayString parts = wxSplit(raw, ';');
    for (size_t i = 0; i < parts.size(); ++i) {
        wxString trimmed = parts[i];
        trimmed.Trim(true);
        trimmed.Trim(false);
        if (trimmed.StartsWith("https=")) {
            httpsProxy = trimmed.AfterFirst('=');
        } else if (trimmed.StartsWith("http=")) {
            httpProxy = trimmed.AfterFirst('=');
        } else if (trimmed.StartsWith("socks=")) {
            socksProxy = trimmed.AfterFirst('=');
        }
    }

    if (!httpsProxy.empty()) {
        return httpsProxy.utf8_str().data();
    }
    if (!httpProxy.empty()) {
        return httpProxy.utf8_str().data();
    }
    if (!socksProxy.empty()) {
        std::string s = socksProxy.utf8_str().data();
        if (s.find("://") == std::string::npos) {
            return "socks5h://" + s;
        }
        return s;
    }
    return {};
}

std::string SystemProxyDetector::QueryWindowsProxy() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
                      0, KEY_READ, &key) != ERROR_SUCCESS) {
        return {};
    }

    DWORD enabled = 0;
    DWORD size = sizeof(enabled);
    RegQueryValueExW(key, L"ProxyEnable", nullptr, nullptr,
                     reinterpret_cast<LPBYTE>(&enabled), &size);

    std::string proxy;
    if (enabled) {
        wchar_t server[512] = {0};
        DWORD len = sizeof(server);
        if (RegQueryValueExW(key, L"ProxyServer", nullptr, nullptr,
                             reinterpret_cast<LPBYTE>(server), &len) == ERROR_SUCCESS) {
            size_t charCount = len / sizeof(wchar_t);
            if (charCount > 0 && server[charCount - 1] == L'\0') {
                charCount--;
            }
            proxy = ParseWindowsProxyString(std::wstring(server, charCount));
        }
    }
    RegCloseKey(key);
    return proxy;
}
#endif

#if !defined(__APPLE__) && !defined(_WIN32)
std::string SystemProxyDetector::QueryLinuxProxy() {
    static const char* kEnvKeys[] = {
        "all_proxy", "ALL_PROXY",
        "https_proxy", "HTTPS_PROXY",
        "http_proxy", "HTTP_PROXY"
    };
    for (const char* key : kEnvKeys) {
        const char* val = std::getenv(key);
        if (val && *val) {
            return std::string(val);
        }
    }
    return {};
}
#endif
