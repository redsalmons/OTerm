#include "SyncCloud.h"
#ifdef OTERM_APPLE_IAP
#include "../License.h"
#endif
#include <nlohmann/json.hpp>

using json = nlohmann::json;

SyncCloud::SyncCloud(const std::string& serverUrl, const std::string& ns,
                     const std::string& secret, const std::string& license)
    : m_http(serverUrl), m_ns(ns), m_secret(secret), m_license(license) {}

std::map<std::string, std::string> SyncCloud::AuthHeaders() const {
    std::map<std::string, std::string> h{{"X-OT-Secret", m_secret}};
    if (!m_license.empty()) h["X-OT-License"] = m_license;
#ifdef OTERM_APPLE_IAP
    // An expired test space must never fall back to the production database.
    if (m_license == "SB-") {
        auto ticket = License::Instance().SandboxTicket();
        if (!ticket.empty()) h["X-OT-License"] = ticket;
    }
#endif
    return h;
}

bool SyncCloud::DoJson(const std::string& method, const std::string& path,
                       const std::string& body, std::string& respOut) {
    auto resp = m_http.Request(method, path, AuthHeaders(), body);
    m_lastStatus = resp.status;
    m_lastError = resp.error;
    if (resp.status < 200 || resp.status >= 300) return false;
    respOut = std::move(resp.body);
    return true;
}

bool SyncCloud::GetManifest(std::string& bodyOut) {
    std::lock_guard<std::mutex> lk(m_mtx);
    return DoJson("GET", "/api/v1/" + m_ns + "/manifest", "", bodyOut);
}

bool SyncCloud::PutManifest(const std::string& body,
                            const std::string& expectedVersion) {
    std::lock_guard<std::mutex> lk(m_mtx);
    auto headers = AuthHeaders();
    headers["X-OT-Expected"] = expectedVersion;
    auto resp = m_http.Request("PUT", "/api/v1/" + m_ns + "/manifest", headers, body);
    m_lastStatus = resp.status;
    m_lastError = resp.error;
    return resp.status >= 200 && resp.status < 300;
}

bool SyncCloud::GetObject(const std::string& name, std::string& bodyOut) {
    std::lock_guard<std::mutex> lk(m_mtx);
    return DoJson("GET", "/api/v1/" + m_ns + "/obj/" + name, "", bodyOut);
}

bool SyncCloud::PutObject(const std::string& name, const std::string& body) {
    std::lock_guard<std::mutex> lk(m_mtx);
    std::string ignored;
    return DoJson("PUT", "/api/v1/" + m_ns + "/obj/" + name, body, ignored);
}

bool SyncCloud::CreatePairCode(const std::string& payload, std::string& codeOut) {
    std::lock_guard<std::mutex> lk(m_mtx);
    json req = {{"ns", m_ns}, {"payload", payload}};
    std::string respBody;
    if (!DoJson("POST", "/api/v1/pair", req.dump(), respBody)) return false;
    try {
        codeOut = json::parse(respBody).value("code", "");
    } catch (...) {
        m_lastError = "bad pair response";
        return false;
    }
    return !codeOut.empty();
}

bool SyncCloud::ClaimPairCode(const std::string& code, std::string& payloadOut) {
    std::lock_guard<std::mutex> lk(m_mtx);
    json req = {{"code", code}};
    // /api/v1/claim is outside the namespace; secret is not required
    auto resp = m_http.Request("POST", "/api/v1/claim", AuthHeaders(), req.dump());
    m_lastStatus = resp.status;
    m_lastError = resp.error;
    if (resp.status < 200 || resp.status >= 300) return false;
    try {
        payloadOut = json::parse(resp.body).value("payload", "");
    } catch (...) {
        m_lastError = "bad claim response";
        return false;
    }
    return !payloadOut.empty();
}
