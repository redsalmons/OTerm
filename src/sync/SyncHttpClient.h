#pragma once

#include <string>
#include <map>

// Minimal blocking HTTPS client over OpenSSL. Used by SyncCloud on the
// sync worker thread — no wx event loop required.
class SyncHttpClient {
public:
    struct Response {
        int status = 0;            // 0 = transport/TLS failure
        std::string body;
        std::string error;         // human-readable transport error
    };

    // url: https://host[:port] (path is appended by caller in Request)
    explicit SyncHttpClient(const std::string& baseUrl);
    ~SyncHttpClient();

    // method: GET/PUT/POST. headers may be empty. body ignored for GET.
    Response Request(const std::string& method,
                     const std::string& path,
                     const std::map<std::string, std::string>& headers,
                     const std::string& body);

private:
    std::string m_host;
    int m_port = 443;
    bool m_tls = true;               // false for http:// base urls
};
