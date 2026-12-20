#include "AccountHttp.h"
#include "LicenseIssuer.h"
#ifdef __APPLE__
#include <curl/curl.h>
#endif

SyncHttpClient::Response AccountRequest(const std::string& path, const std::string& body,
                                        const std::string& session) {
    const bool github = path == "/login/device/code" || path == "/login/oauth/access_token";
    const std::string origin = github ? "https://github.com" : kAccountOrigin;
    if (origin.rfind("https://", 0) != 0 || (github && !session.empty())) return {};
    std::map<std::string, std::string> headers{
        {"Accept", "application/json"},
        {"Content-Type", github ? "application/x-www-form-urlencoded" : "application/json"}
    };
    if (!session.empty()) headers["Authorization"] = "Bearer " + session;
#ifdef __APPLE__
    // The bundled OpenSSL has no macOS trust store. System curl uses native roots.
    SyncHttpClient::Response response;
    CURL* curl = curl_easy_init();
    if (!curl) return response;
    curl_slist* list = nullptr;
    for (const auto& [name, value] : headers)
        list = curl_slist_append(list, (name + ": " + value).c_str());
    curl_easy_setopt(curl, CURLOPT_URL, (origin + path).c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    if (!body.empty()) curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
        +[](char* data, size_t size, size_t count, void* target) -> size_t {
            static_cast<std::string*>(target)->append(data, size * count);
            return size * count;
        });
    long status = 0;
    if (curl_easy_perform(curl) == CURLE_OK)
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    response.status = static_cast<int>(status);
    curl_easy_cleanup(curl);
    curl_slist_free_all(list);
    return response;
#else
    return SyncHttpClient(origin).Request(body.empty() ? "GET" : "POST", path, headers, body);
#endif
}
