#include "AccountHttp.h"
#include "LicenseIssuer.h"
#include <curl/curl.h>
#include <cstdio>
#include <thread>
#include <chrono>
#ifdef __APPLE__
#include <os/log.h>
#include <SystemConfiguration/SystemConfiguration.h>
#elif defined(_WIN32)
#include <wx/msw/wrapwin.h>
#include <wx/string.h>
#include <wx/arrstr.h>
#endif

namespace {

// The account endpoints often sit behind captive/unreliable routes, so the
// OS-configured HTTP(S) proxy (if any) applies here too. Linux gets this for
// free through libcurl's http_proxy/https_proxy environment handling.
std::string SystemProxy() {
#if defined(__APPLE__)
    const auto store = SCDynamicStoreCopyProxies(nullptr);
    if (!store) return {};
    const auto enabled = [&store](CFStringRef key) {
        int value = 0;
        if (auto ref = static_cast<CFNumberRef>(CFDictionaryGetValue(store, key)))
            CFNumberGetValue(ref, kCFNumberIntType, &value);
        return value != 0;
    };
    CFStringRef hostKey = kSCPropNetProxiesHTTPProxy, portKey = kSCPropNetProxiesHTTPPort;
    if (enabled(kSCPropNetProxiesHTTPSEnable)) {
        hostKey = kSCPropNetProxiesHTTPSProxy;
        portKey = kSCPropNetProxiesHTTPSPort;
    } else if (!enabled(kSCPropNetProxiesHTTPEnable)) {
        CFRelease(store);
        return {};
    }
    std::string proxy;
    auto host = static_cast<CFStringRef>(CFDictionaryGetValue(store, hostKey));
    auto portRef = static_cast<CFNumberRef>(CFDictionaryGetValue(store, portKey));
    char name[256];
    int port = 0;
    if (host && portRef &&
        CFStringGetCString(host, name, sizeof(name), kCFStringEncodingUTF8) &&
        CFNumberGetValue(portRef, kCFNumberIntType, &port) && port > 0)
        proxy = std::string(name) + ":" + std::to_string(port);
    CFRelease(store);
    return proxy;
#elif defined(_WIN32)
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings",
                      0, KEY_READ, &key) != ERROR_SUCCESS) return {};
    DWORD enabled = 0, size = sizeof(enabled);
    RegQueryValueExW(key, L"ProxyEnable", nullptr, nullptr,
                     reinterpret_cast<LPBYTE>(&enabled), &size);
    std::string proxy;
    if (enabled) {
        wchar_t server[512];
        DWORD len = sizeof(server);
        if (RegQueryValueExW(key, L"ProxyServer", nullptr, nullptr,
                           reinterpret_cast<LPBYTE>(server), &len) == ERROR_SUCCESS) {
            const wxString raw(server, len / sizeof(wchar_t) - 1);
            wxString picked = raw;
            if (raw.Contains('=')) {
                for (const auto& entry : wxSplit(raw, ';'))
                    if (entry.StartsWith("https=")) picked = entry.AfterFirst('=');
            }
            proxy = picked.utf8_str().data();
        }
    }
    RegCloseKey(key);
    return proxy;
#else
    return {};
#endif
}

bool Transient(CURLcode result, long status) {
    if (result == CURLE_OK) return status == 502 || status == 503 || status == 504;
    return result == CURLE_COULDNT_CONNECT || result == CURLE_COULDNT_RESOLVE_HOST ||
           result == CURLE_OPERATION_TIMEDOUT || result == CURLE_RECV_ERROR ||
           result == CURLE_SEND_ERROR || result == CURLE_GOT_NOTHING ||
           result == CURLE_HTTP2 || result == CURLE_HTTP2_STREAM;
}

void LogFailure(CURL* curl, const std::string& path, int attempt, CURLcode code, long status) {
    double dns = 0, tcp = 0, tls = 0, total = 0;
    curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME, &dns);
    curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME, &tcp);
    curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME, &tls);
    curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &total);
    // Never log OAuth state, authorization headers, response data or transaction tickets.
    char line[256];
    std::snprintf(line, sizeof(line),
        "OTerm account %s attempt=%d curl=%d HTTP=%ld dns=%.3f tcp=%.3f tls=%.3f total=%.3f",
        path.substr(0, path.find('?')).c_str(), attempt, static_cast<int>(code), status, dns, tcp, tls, total);
#ifdef __APPLE__
    os_log_error(OS_LOG_DEFAULT, "%{public}s", line);
#else
    std::fprintf(stderr, "%s\n", line);
#endif
}
}

SyncHttpClient::Response AccountRequest(const std::string& path, const std::string& body,
                                        const std::string& session, const std::string& license) {
    const bool github = path == "/login/device/code" || path == "/login/oauth/access_token";
    const std::string origin = github ? "https://github.com" : kAccountOrigin;
    if (origin.rfind("https://", 0) != 0 || (github && !session.empty())) return {};
    std::map<std::string, std::string> headers{
        {"Accept", "application/json"},
        {"Content-Type", github ? "application/x-www-form-urlencoded" : "application/json"}
    };
    if (!session.empty()) headers["Authorization"] = "Bearer " + session;
    if (!license.empty()) headers["X-OT-License"] = license;
    static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    if (initialized != CURLE_OK) return {};
    // OAuth poll consumes its result, so only idempotent calls may be
    // replayed: the two GET reads plus the auth "start" POSTs, which just
    // mint a fresh state token on every call.
    const bool retryable =
        (body.empty() && (path == "/api/v1/me" || path == "/api/v1/iap/account")) ||
        (path.size() > 11 && path.rfind("/api/v1/auth/", 0) == 0 &&
         path.compare(path.size() - 6, 6, "/start") == 0);
    SyncHttpClient::Response response;
    CURL* curl = curl_easy_init();
    if (!curl) return response;
    curl_slist* list = nullptr;
    for (const auto& [name, value] : headers)
        list = curl_slist_append(list, (name + ": " + value).c_str());
    curl_easy_setopt(curl, CURLOPT_URL, (origin + path).c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    static const std::string proxy = SystemProxy();
    if (!proxy.empty()) curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 12L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, retryable ? 9L : 20L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (!body.empty()) curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
        +[](char* data, size_t size, size_t count, void* target) -> size_t {
            static_cast<std::string*>(target)->append(data, size * count);
            return size * count;
        });
    for (int attempt = 1; ; ++attempt) {
        response.body.clear();
        long status = 0;
        const auto code = curl_easy_perform(curl);
        if (code == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (code != CURLE_OK || status >= 400) LogFailure(curl, path, attempt, code, status);
        if (attempt == 1 && retryable && Transient(code, status)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(300));
            curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 1L);
            curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, static_cast<long>(CURL_HTTP_VERSION_1_1));
            continue;
        }
        response.status = static_cast<int>(status);
        if (code != CURLE_OK) {
            response.body.clear();
            response.error = code == CURLE_OPERATION_TIMEDOUT ? "timeout" : curl_easy_strerror(code);
        }
        break;
    }
    curl_easy_cleanup(curl);
    curl_slist_free_all(list);
    return response;
}
