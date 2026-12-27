#include "SyncState.h"
#include "../CryptoUtils.h"
#include "../DeviceConfig.h"
#include "../GlobalConfig.h"

#include <nlohmann/json.hpp>
#include <fstream>
#include <filesystem>
#include <wx/utils.h>

#ifndef _WIN32
#include <sys/stat.h>
#endif

using json = nlohmann::json;

static const char* kSecretName = "secret";
static const char* kPrivateKeyName = "private.pem";
static const char* kVaultSecretKey = "oterm.sync.secret";
static const char* kVaultPrivateKey = "oterm.sync.private_key";

SyncState& SyncState::Instance() {
    static SyncState s;
    return s;
}

std::string SyncState::SyncDir() const {
    return GlobalConfig::GetConfigPath() + "/sync";
}

// Secret material: OS vault on macOS/Windows; 0600 file elsewhere
// (same protection level as ~/.ssh private keys).
bool SyncState::StoreSecret(const std::string& name, const std::string& value) {
    const std::string vaultKey = name == kSecretName ? kVaultSecretKey
                                                   : kVaultPrivateKey;
    if (DeviceConfig::StoreCredential(vaultKey, value)) return true;

    // Fallback: 0600 file
    std::error_code ec;
    std::filesystem::create_directories(SyncDir(), ec);
    std::string path = SyncDir() + "/" + name;
    if (!GlobalConfig::WriteFileAtomic(path, value)) return false;
#ifndef _WIN32
    chmod(path.c_str(), 0600);
#endif
    return true;
}

std::string SyncState::LoadSecret(const std::string& name) const {
    const std::string vaultKey = name == kSecretName ? kVaultSecretKey
                                                   : kVaultPrivateKey;
    std::string v = DeviceConfig::LoadCredential(vaultKey);
    if (!v.empty()) return v;

    std::ifstream f(SyncDir() + "/" + name, std::ios::binary);
    if (!f.is_open()) return "";
    return std::string((std::istreambuf_iterator<char>(f)),
                       std::istreambuf_iterator<char>());
}

std::string SyncState::Fingerprint() const {
    return m_publicDer.empty() ? "" : CryptoUtils::PubkeyFingerprint(m_publicDer);
}

std::string SyncState::PublicB64() const {
    return CryptoUtils::Base64Encode(m_publicDer);
}

void SyncState::SetDeviceName(const std::string& name) {
    m_deviceName = name;
}

void SyncState::SetEnabled(bool on) {
    m_enabled = on;
}

bool SyncState::Join(const std::string& server, const std::string& ns,
                     const std::string& secret, const std::string& founderFp,
                     bool sandbox) {
    m_server = server;
    m_sandbox = sandbox;
    m_ns = ns;
    m_founderFp = founderFp;
    if (!StoreSecret(kSecretName, secret)) return false;
    m_secret = secret;
    m_enabled = true;
    return Save();
}

void SyncState::Leave() {
    m_enabled = false;
    m_sandbox = false;
    m_ns.clear();
    m_secret.clear();
    m_founderFp.clear();
    m_floorVersion = 0;
    m_lastManifest.clear();
    StoreSecret(kSecretName, "");
    Save();
}

bool SyncState::EnsureIdentity() {
    if (HasIdentity()) return true;
    CryptoUtils::RsaKeyPair kp;
    if (!CryptoUtils::RsaGenerate(kp, 3072)) return false;
    m_publicDer = kp.public_der;
    if (!StoreSecret(kPrivateKeyName, kp.private_pem)) return false;
    m_privatePem = kp.private_pem;
    return Save();
}

void SyncState::MarkDeleted(const std::string& entryId, long ts) {
    m_tombstones[entryId] = ts;
    Save();
}

bool SyncState::Tombstoned(const std::string& entryId) const {
    return m_tombstones.count(entryId) > 0;
}

long SyncState::TombstoneAt(const std::string& entryId) const {
    auto it = m_tombstones.find(entryId);
    return it == m_tombstones.end() ? 0 : it->second;
}

void SyncState::PruneTombstones(long keepSeconds) {
    long now = (long)time(nullptr);
    for (auto it = m_tombstones.begin(); it != m_tombstones.end();) {
        if (now - it->second > keepSeconds) it = m_tombstones.erase(it);
        else ++it;
    }
}

bool SyncState::Load() {
    std::ifstream f(SyncDir() + "/state.json");
    if (!f.is_open()) return false;
    try {
        json j = json::parse(f);
        m_enabled = j.value("enabled", false);
        m_server = j.value("server", "");
        m_sandbox = j.value("sandbox", false);
        m_ns = j.value("ns", "");
        m_founderFp = j.value("founder_fp", "");
        m_deviceName = j.value("device_name", "");
        m_floorVersion = j.value("floor_version", 0L);
        m_lastManifest = j.value("last_manifest", "");
        m_lastSyncAt = j.value("last_sync_at", 0L);
        m_lastError = j.value("last_error", "");
        m_publicDer = CryptoUtils::Base64Decode(j.value("pubkey", ""));
        m_tombstones.clear();
        if (j.contains("tombstones") && j["tombstones"].is_object()) {
            for (auto& [k, v] : j["tombstones"].items()) {
                m_tombstones[k] = v.get<long>();
            }
        }
    } catch (...) {
        return false;
    }
    m_secret = LoadSecret(kSecretName);
    m_privatePem = LoadSecret(kPrivateKeyName);
    return true;
}

bool SyncState::Save() {
    std::error_code ec;
    std::filesystem::create_directories(SyncDir(), ec);
    json j;
    j["enabled"] = m_enabled;
    j["server"] = m_server;
    if (m_sandbox) j["sandbox"] = true;
    j["ns"] = m_ns;
    j["founder_fp"] = m_founderFp;
    j["device_name"] = m_deviceName;
    j["floor_version"] = m_floorVersion;
    j["last_manifest"] = m_lastManifest;
    j["last_sync_at"] = m_lastSyncAt;
    if (!m_lastError.empty()) j["last_error"] = m_lastError;
    j["pubkey"] = CryptoUtils::Base64Encode(m_publicDer);
    j["tombstones"] = m_tombstones;
    return GlobalConfig::WriteFileAtomic(SyncDir() + "/state.json", j.dump(2));
}
