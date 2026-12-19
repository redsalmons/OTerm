#pragma once

#include "SyncStore.h"
#include "SyncHttpClient.h"
#include <memory>
#include <mutex>

// HTTPS implementation of the sync protocol (see cfserver/SPEC.md).
// Blocking calls; internally serialized so UI and worker threads can
// share one instance.
class SyncCloud : public ISyncStore {
public:
    SyncCloud(const std::string& serverUrl, const std::string& ns,
              const std::string& secret);

    bool GetManifest(std::string& bodyOut) override;
    bool PutManifest(const std::string& body,
                     const std::string& expectedVersion) override;
    bool GetObject(const std::string& name, std::string& bodyOut) override;
    bool PutObject(const std::string& name, const std::string& body) override;

    bool CreatePairCode(const std::string& payload, std::string& codeOut) override;
    bool ClaimPairCode(const std::string& code, std::string& payloadOut) override;

    int  LastHttpStatus() const override { return m_lastStatus; }
    std::string LastError() const override { return m_lastError; }

private:
    SyncHttpClient m_http;
    std::string m_ns;
    std::string m_secret;
    std::mutex m_mtx;
    int m_lastStatus = 0;
    std::string m_lastError;

    std::map<std::string, std::string> AuthHeaders() const;
    bool DoJson(const std::string& method, const std::string& path,
                const std::string& body, std::string& respOut);
};
