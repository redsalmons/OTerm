#pragma once

#include <string>
#include <map>

// Local sync state persisted under <config>/sync/.
//   state.json   — non-secret fields (ns, server, pubkey, floor, tombstones)
//   secret       — sync_secret (0600 file or OS vault)
//   private.pem  — RSA private key (0600 file or OS vault)
//
// Identity = RSA keypair. The public key fingerprint IS the device identity;
// there is no separate device_id.
class SyncState {
public:
    static SyncState& Instance();

    bool Load();
    bool Save();

    // ---- space membership ----
    bool Joined() const { return !m_ns.empty() && !m_secret.empty(); }
    bool Enabled() const { return m_enabled && Joined(); }
    bool Sandbox() const { return m_sandbox; }
    const std::string& Server() const { return m_server; }
    const std::string& Ns() const { return m_ns; }
    const std::string& Secret() const { return m_secret; }
    const std::string& FounderFp() const { return m_founderFp; }
    void SetEnabled(bool on);

    bool Join(const std::string& server, const std::string& ns,
              const std::string& secret, const std::string& founderFp,
              bool sandbox);
    void Leave();

    // ---- identity ----
    bool HasIdentity() const { return !m_publicDer.empty(); }
    bool EnsureIdentity();            // generate + persist if absent
    const std::string& PublicDer() const { return m_publicDer; }
    const std::string& PrivatePem() const { return m_privatePem; }
    std::string Fingerprint() const;
    std::string PublicB64() const;
    const std::string& DeviceName() const { return m_deviceName; }
    void SetDeviceName(const std::string& name);

    // ---- anti-rollback floor ----
    long FloorVersion() const { return m_floorVersion; }
    void SetFloorVersion(long v) { m_floorVersion = v; }

    // ---- diff snapshot ----
    const std::string& LastManifestBody() const { return m_lastManifest; }
    void SetLastManifestBody(const std::string& body) { m_lastManifest = body; }

    // ---- device-entry tombstones (device list entries, not sync members) ----
    void MarkDeleted(const std::string& entryId, long ts);
    bool Tombstoned(const std::string& entryId) const;
    long TombstoneAt(const std::string& entryId) const;
    const std::map<std::string, long>& Tombstones() const { return m_tombstones; }
    void PruneTombstones(long keepSeconds);

    // ---- timestamps ----
    long LastSyncAt() const { return m_lastSyncAt; }
    void SetLastSyncAt(long t) { m_lastSyncAt = t; }

    // ---- diagnostics ----
    const std::string& LastError() const { return m_lastError; }
    void SetLastError(const std::string& e) { m_lastError = e; }

private:
    SyncState() = default;
    std::string SyncDir() const;
    bool StoreSecret(const std::string& name, const std::string& value);
    std::string LoadSecret(const std::string& name) const;

    bool m_enabled = false;
    std::string m_server;
    bool m_sandbox = false;
    std::string m_ns;
    std::string m_secret;        // loaded from vault / 0600 file
    std::string m_founderFp;
    std::string m_deviceName;

    std::string m_publicDer;     // DER bytes (b64 in state.json)
    std::string m_privatePem;    // from vault / 0600 file

    long m_floorVersion = 0;
    std::string m_lastManifest;
    std::map<std::string, long> m_tombstones;
    long m_lastSyncAt = 0;
    std::string m_lastError;
};
