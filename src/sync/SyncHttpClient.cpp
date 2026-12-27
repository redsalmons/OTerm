#include "SyncHttpClient.h"
#include "../SystemProxyDetector.h"
#include <curl/curl.h>

SyncHttpClient::SyncHttpClient(const std::string& baseUrl) {
    static const auto initialized = curl_global_init(CURL_GLOBAL_DEFAULT);
    (void)initialized;
    m_baseUrl = baseUrl;
    while (!m_baseUrl.empty() && m_baseUrl.back() == '/') {
        m_baseUrl.pop_back();
    }
}

SyncHttpClient::~SyncHttpClient() = default;

SyncHttpClient::Response SyncHttpClient::Request(
    const std::string& method,
    const std::string& path,
    const std::map<std::string, std::string>& headers,
    const std::string& body) {
    Response resp;
    CURL* curl = curl_easy_init();
    if (!curl) {
        resp.error = "curl init failed";
        return resp;
    }

    std::string url = m_baseUrl;
    if (!path.empty()) {
        if (path.front() != '/') url += '/';
        url += path;
    }

    curl_slist* headerList = nullptr;
    if (headers.find("Content-Type") == headers.end() && headers.find("content-type") == headers.end()) {
        headerList = curl_slist_append(headerList, "Content-Type: application/json");
    }
    for (const auto& [k, v] : headers) {
        headerList = curl_slist_append(headerList, (k + ": " + v).c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headerList);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);

    std::string proxy = SystemProxyDetector::GetProxyForUrl(url);
    if (!proxy.empty()) {
        curl_easy_setopt(curl, CURLOPT_PROXY, proxy.c_str());
    }

    if (method == "GET") {
        curl_easy_setopt(curl, CURLOPT_HTTPGET, 1L);
    } else if (method == "PUT") {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    } else if (method == "POST") {
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    } else {
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, method.c_str());
        if (!body.empty()) {
            curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
            curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
        }
    }

    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &resp.body);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION,
        +[](char* data, size_t size, size_t count, void* target) -> size_t {
            static_cast<std::string*>(target)->append(data, size * count);
            return size * count;
        });

    CURLcode code = curl_easy_perform(curl);
    if (code == CURLE_OK) {
        long status = 0;
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        resp.status = static_cast<int>(status);
    } else {
        resp.status = 0;
        resp.error = (code == CURLE_OPERATION_TIMEDOUT) ? "timeout" : curl_easy_strerror(code);
    }

    curl_easy_cleanup(curl);
    if (headerList) {
        curl_slist_free_all(headerList);
    }
    return resp;
}
