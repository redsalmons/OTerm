#include "License.h"
#include "LicenseIssuer.h"
#include "CryptoUtils.h"
#include "GlobalConfig.h"
#include "AccountHttp.h"

#include <nlohmann/json.hpp>
#include <fstream>
#include <filesystem>
#include <thread>
#include <cctype>
#include <ctime>

#ifndef _WIN32
#include <sys/stat.h>
#endif

using json = nlohmann::json;

namespace {

const char* kB32 = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

std::string B32Decode(const std::string& s) {
    int bits = 0, value = 0;
    std::string out;
    for (char c : s) {
        const char* p = strchr(kB32, toupper((unsigned char)c));
        if (!p) return "";
        value = (value << 5) | int(p - kB32);
        bits += 5;
        if (bits >= 8) { out += char((value >> (bits - 8)) & 0xff); bits -= 8; }
    }
    return out;
}

std::string Unhex(const std::string& s) {
    std::string out;
    out.reserve(s.size() / 2);
    for (size_t i = 0; i + 1 < s.size(); i += 2)
        out += char(std::stoul(s.substr(i, 2), nullptr, 16));
    return out;
}

} // namespace

License& License::Instance() {
    static License s;
    return s;
}

License::License() {
    Load();
}

bool License::Parse(const std::string& key, const std::string& account,
                    Info& infoOut) {
    if (key.rfind("OT-", 0) != 0) return false;
    const auto dash = key.find('-', 3);
    if (dash == std::string::npos || key.find('-', dash + 1) != std::string::npos)
        return false;
    const std::string payload = B32Decode(key.substr(3, dash - 3));
    const std::string sig = B32Decode(key.substr(dash + 1));
    if (payload.size() != 15 || payload[0] != 1 || sig.size() != 64)
        return false;
    const std::string pub = Unhex(kLicenseIssuerPubKeyHex);
    // Two-mode verify (cfserver/SPEC.md §1.1): unbound keys sign the
    // payload; bound keys sign payload‖account_id. Deterministic Ed25519
    // means at most one mode verifies.
    bool bound = false;
    if (!CryptoUtils::Ed25519Verify(pub, payload, sig)) {
        if (account.empty() ||
            !CryptoUtils::Ed25519Verify(pub, payload + account, sig))
            return false;
        bound = true;
    }

    infoOut.valid = true;
    infoOut.bound = bound;
    infoOut.account = bound ? account : "";
    static const char* kHex = "0123456789abcdef";
    for (int i = 1; i < 9; i++) {
        const unsigned char b = (unsigned char)payload[i];
        infoOut.lid += kHex[b >> 4];
        infoOut.lid += kHex[b & 15];
    }
    infoOut.feat = ((unsigned char)payload[9] << 8) | (unsigned char)payload[10];
    infoOut.issuedDays =
        ((unsigned char)payload[11] << 24) | ((unsigned char)payload[12] << 16) |
        ((unsigned char)payload[13] << 8) | (unsigned char)payload[14];
    return true;
}

std::string License::LicensePath() const {
    return GlobalConfig::GetConfigPath() + "/license";
}

std::string License::DeviceIdPath() const {
    return GlobalConfig::GetConfigPath() + "/device.id";
}

void License::Load() {
    std::ifstream f(LicensePath());
    if (!f.is_open()) return;
    std::string key, account;
    std::getline(f, key);
    std::getline(f, account);   // bound keys persist "provider:subject"
    while (!key.empty() && isspace((unsigned char)key.back())) key.pop_back();
    while (!account.empty() && isspace((unsigned char)account.back())) account.pop_back();
    Info info;
    if (!Parse(key, account, info)) return;
    std::lock_guard<std::mutex> lk(m_mtx);
    m_key = key;
    m_account = account;
    m_info = info;
}

bool License::Persist(const std::string& key, const std::string& account) const {
    std::string path = LicensePath();
    if (!GlobalConfig::WriteFileAtomic(path, key + "\n" + account)) return false;
#ifndef _WIN32
    chmod(path.c_str(), 0600);
#endif
    return true;
}

std::string License::Key() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_key;
}

License::Access License::GetAccess() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_localSuppressed) return {Entitlement::Free};
    if (m_info.valid) return {Entitlement::Pro};
    if (m_sandboxExpiry > std::time(nullptr)) return {Entitlement::SandboxPro, m_sandboxExpiry};
    return {Entitlement::Free};
}

void License::SetLocalSuppressed(bool suppressed) {
    std::lock_guard<std::mutex> lk(m_mtx);
    m_localSuppressed = suppressed;
}

bool License::Pro() const {
    return GetAccess().type != Entitlement::Free;
}

// Never persist a test grant or expose it as an issuer-signed Key().
bool License::SetSandbox(const std::string& ticket, int64_t expires) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (!ticket.empty() && (ticket.size() != 67 || ticket.rfind("SB-", 0) != 0 ||
                            expires <= std::time(nullptr))) return false;
    m_sandboxTicket = ticket;
    m_sandboxExpiry = ticket.empty() ? 0 : expires;
    return true;
}

std::string License::SandboxTicket() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    // The ticket is an account-scoped grant; a locally activated key bound
    // to a different account must not mask it. Callers decide auth order.
    return m_sandboxExpiry > std::time(nullptr) ? m_sandboxTicket : "";
}

License::Info License::GetInfo() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_info;
}

bool License::Activated() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_activated;
}

std::string License::LastError() const {
    std::lock_guard<std::mutex> lk(m_mtx);
    return m_lastError;
}

std::string License::DeviceId() {
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (!m_deviceId.empty()) return m_deviceId;
    }
    std::string id;
    {
        std::ifstream f(DeviceIdPath());
        if (f.is_open()) f >> id;
    }
    if (id.size() < 16) {
        id = CryptoUtils::RandomHex(16);
        std::error_code ec;
        std::filesystem::create_directories(GlobalConfig::GetConfigPath(), ec);
        if (GlobalConfig::WriteFileAtomic(DeviceIdPath(), id)) {
#ifndef _WIN32
            chmod(DeviceIdPath().c_str(), 0600);
#endif
        }
    }
    std::lock_guard<std::mutex> lk(m_mtx);
    m_deviceId = id;
    return m_deviceId;
}

bool License::Set(const std::string& key, const std::string& account,
                  const std::string& token, std::string& errOut) {
    std::string trimmed = key;
    while (!trimmed.empty() && isspace((unsigned char)trimmed.back()))
        trimmed.pop_back();
    Info info;
    if (!Parse(trimmed, account, info)) {
        errOut = "invalid license key";
        return false;
    }
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        // A retry must not mistake a failed disk write for delivered content.
        if (!Persist(trimmed, info.bound ? account : "")) {
            errOut = "cannot store license";
            return false;
        }
        m_key = trimmed;
        m_account = info.bound ? account : "";
        m_token = token;
        m_info = info;
        m_activated = false;
        m_lastError.clear();
    }
    std::thread([this] { TryActivate(); }).detach();
    return true;
}

void License::Clear() {
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_key.clear();
        m_account.clear();
        m_token.clear();
        m_info = Info{};
        m_activated = false;
    }
    std::error_code ec;
    std::filesystem::remove(LicensePath(), ec);
}

void License::TryActivate() {
    if (std::string(kAccountOrigin).rfind("https://", 0) != 0) {
        std::lock_guard<std::mutex> lk(m_mtx);
        m_lastError = "HTTPS account service not configured";
        return;
    }
    std::string key, deviceId, token;
    {
        std::lock_guard<std::mutex> lk(m_mtx);
        if (m_activating || m_key.empty()) return;
        m_activating = true;
        key = m_key;
        deviceId = m_deviceId.empty() ? "" : m_deviceId;
        token = m_token;
    }
    if (deviceId.empty()) deviceId = DeviceId();

    const json req = {{"key", key}, {"device_id", deviceId}};
    const auto resp = AccountRequest("/api/v1/activate", req.dump(), token);

    bool hardRefusal = false;
    std::string err;
    if (resp.status >= 200 && resp.status < 300) {
        // ok
    } else if (resp.status == 0) {
        err = "account service unreachable";
    } else {
        try { err = json::parse(resp.body).value("error", "activation_failed"); }
        catch (...) { err = "activation_failed"; }
        hardRefusal = resp.status == 403 && err == "revoked";
    }

    std::lock_guard<std::mutex> lk(m_mtx);
    m_activating = false;
    if (key != m_key) return;
    if (err.empty()) {
        m_activated = true;
        m_lastError.clear();
    } else {
        m_lastError = err;
        if (hardRefusal) {
            m_key.clear();
            m_info = Info{};
            m_activated = false;
            std::error_code ec;
            std::filesystem::remove(LicensePath(), ec);
        }
    }
}
