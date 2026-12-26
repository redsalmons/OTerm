#pragma once

#include <string>
#include <mutex>
#include <cstdint>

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
        bool bound = false;   // signature covers payload‖account (SPEC §1.1)
        std::string lid;      // 16-hex license id
        std::string account;  // "provider:subject" the key is bound to (bound only)
        int feat = 0;
        long issuedDays = 0;
    };

    static License& Instance();

    enum class Entitlement { Free, SandboxPro, Pro };
    struct Access {
        Entitlement type;
        int64_t expiresAt = 0;
    };
    Access GetAccess() const;
    std::string Key() const;
    bool Pro() const;
    bool SetSandbox(const std::string& ticket, int64_t expires);
    std::string SandboxTicket() const;
    // While a session is pending /me verification the account service is the
    // source of truth: locally persisted keys and sandbox tickets must not
    // surface as Pro (stale files, copied keys, offline caches). Cleared on
    // sign-out so the manual self-hosted key path still works.
    void SetLocalSuppressed(bool suppressed);
    Info GetInfo() const;
    bool Activated() const;
    std::string LastError() const;

    // Stable per-install device id (random, persisted, not tied to sync).
    std::string DeviceId();

    // Verify signature -> persist -> activate in background.
    // `account` is the "provider:subject" id used for bound keys and is
    // persisted alongside the key so offline verification still works;
    // `token` (optional session) lets the server enforce ownership.
    // Only signature-level rejection makes Set() fail; server refusals
    // (revoked) revoke the grant via the activation
    // callback and surface through LastError().
    bool Set(const std::string& key, const std::string& account,
             const std::string& token, std::string& errOut);
    void Clear();

    static bool Parse(const std::string& key, const std::string& account,
                      Info& infoOut);

private:
    License();
    void Load();
    bool Persist(const std::string& key, const std::string& account) const;
    void TryActivate();     // blocking; invoked on a detached thread
    std::string LicensePath() const;
    std::string DeviceIdPath() const;

    mutable std::mutex m_mtx;
    std::string m_key;
    std::string m_account;  // persisted with the key for bound verification
    std::string m_token;    // last session seen by Set(), activation only
    Info m_info;
    bool m_activated = false;
    bool m_activating = false;
    std::string m_lastError;
    std::string m_deviceId;
    std::string m_sandboxTicket;
    int64_t m_sandboxExpiry = 0;
    bool m_localSuppressed = false;
};
