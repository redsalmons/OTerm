#pragma once

#include <string>
#include <mutex>

// Holds the user's "OT-..." license key.
//
// Pro unlock is decided locally by the issuer Ed25519 signature
// (LicenseIssuer.h) — no network or account is required to use Pro.
// The Worker /api/v1/activate call only performs device accounting and
// runs on a detached thread: a hard refusal (revoked)
// revokes the local grant, a transport failure changes nothing
// (local-first: offline activation is allowed).
class License {
public:
    struct Info {
        bool valid = false;
        std::string lid;      // 16-hex license id
        int feat = 0;
        long issuedDays = 0;
    };

    static License& Instance();

    std::string Key() const;
    bool Pro() const;
    Info GetInfo() const;
    bool Activated() const;
    std::string LastError() const;

    // Stable per-install device id (random, persisted, not tied to sync).
    std::string DeviceId();

    // Verify signature -> persist -> activate in background.
    // Only signature-level rejection makes Set() fail; server refusals
    // (revoked) revoke the grant via the activation
    // callback and surface through LastError().
    bool Set(const std::string& key, std::string& errOut);
    void Clear();

    static bool Parse(const std::string& key, Info& infoOut);

private:
    License();
    void Load();
    bool Persist() const;
    void TryActivate();     // blocking; invoked on a detached thread
    std::string LicensePath() const;
    std::string DeviceIdPath() const;

    mutable std::mutex m_mtx;
    std::string m_key;
    Info m_info;
    bool m_activated = false;
    bool m_activating = false;
    std::string m_lastError;
    std::string m_deviceId;
};
