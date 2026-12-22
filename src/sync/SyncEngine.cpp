#include "SyncEngine.h"
#include "SyncCloud.h"
#include "SyncState.h"
#include "SyncManifest.h"
#include "../CryptoUtils.h"
#include "../DeviceConfig.h"
#include "../GlobalConfig.h"
#include "../License.h"
#include "../LicenseIssuer.h"

#include <ctime>

using json = nlohmann::json;

static const char* kObjKeys = "keys";
static const char* kObjDevices = "devices";
static const char* kObjSettings = "settings";
static const long kTombstoneKeepSeconds = 30L * 24 * 3600;

SyncEngine& SyncEngine::Instance() {
    static SyncEngine s;
    return s;
}

// ---------- public control ----------

bool SyncEngine::Enabled() const {
    return SyncState::Instance().Enabled();
}

bool SyncEngine::Syncing() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_syncing;
}

long SyncEngine::LastSyncAt() const { return m_lastSyncAt; }

std::string SyncEngine::LastError() const {
    std::lock_guard<std::mutex> lk(m_mutex);
    return m_lastError;
}

void SyncEngine::RequestSync() {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        EnsureWorker();
        m_syncRequested = true;
        m_forcePush = true;
    }
    m_cv.notify_one();
}

void SyncEngine::MarkDirty() {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        if (!Enabled()) return;
        EnsureWorker();
        m_dirty = true;
        m_syncRequested = true;
    }
    m_cv.notify_one();
}

void SyncEngine::Flush() {
    if (!Enabled()) return;
    std::unique_lock<std::mutex> lk(m_mutex);
    if (!m_running) return;
    if (m_dirty || m_syncing) {
        m_syncRequested = true;
        m_forcePush = true;
        lk.unlock();
        m_cv.notify_one();
        lk.lock();
        // Bounded wait for the final push so exit doesn't drop changes.
        m_cv.wait_for(lk, std::chrono::seconds(8), [&] {
            return !m_syncing && !m_syncRequested && !m_dirty;
        });
    }
}

void SyncEngine::Shutdown() {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        m_running = false;
    }
    m_cv.notify_one();
    if (m_worker.joinable()) m_worker.join();
}

std::vector<SyncMember> SyncEngine::MembersSnapshot() {
    std::lock_guard<std::mutex> lk(m_membersMtx);
    std::vector<SyncMember> out;
    for (const auto* m : m_members.Valid()) out.push_back(*m);
    return out;
}

std::vector<SyncMember> SyncEngine::PendingSnapshot() {
    std::lock_guard<std::mutex> lk(m_membersMtx);
    std::vector<SyncMember> out;
    for (const auto* m : m_members.Pending()) out.push_back(*m);
    return out;
}

// ---------- space lifecycle ----------

static bool CanJoinServer([[maybe_unused]] const std::string& server, std::string& error) {
#ifdef OTERM_APPLE_IAP
    if (!License::Instance().SandboxTicket().empty() && server != kAccountOrigin) {
        error = "Sandbox sync requires the OceanTerm account server.";
        return false;
    }
#endif
    if (License::Instance().Pro()) return true;
    error = "pro license required";
    return false;
}

bool SyncEngine::CreateSpace(const std::string& serverUrl, std::string& errOut) {
    // Space creation is a Pro capability: servers require the license
    // signature on the first write (cfserver/SPEC.md §1.1).
    if (!CanJoinServer(serverUrl, errOut)) return false;
    auto& st = SyncState::Instance();
    st.Load();
    if (!st.EnsureIdentity()) {
        errOut = "keygen failed";
        return false;
    }
    // New space
    std::string ns = CryptoUtils::RandomHex(16);
    std::string secret = CryptoUtils::RandomHex(16);
    if (!st.Join(serverUrl, ns, secret, st.Fingerprint())) {
        errOut = "cannot save state";
        return false;
    }
    // Founder members table + empty manifest
    m_members.SetNs(ns);
    m_members.AddFounder(st.PublicB64(), st.DeviceName(),
                         (long)time(nullptr), st.PrivatePem());
    if (!EnsureStore()) {
        errOut = "connect failed";
        return false;
    }
    if (!PushObject(kObjKeys, json::parse(m_members.Serialize()), errOut)) {
        return false;
    }
    SyncManifest mf;
    mf.version = 1;
    mf.Set(kObjKeys, 1, CryptoUtils::Sha256Hex(m_members.Serialize()),
           (long)time(nullptr));
    if (!PushManifest(json::parse(mf.Serialize()), "none", errOut)) {
        return false;
    }
    RequestSync();
    return true;
}

bool SyncEngine::JoinSpace(const std::string& serverUrl,
                           const std::string& code, std::string& errOut) {
    // Same Pro gate as CreateSpace: member writes are license-signed too.
    if (!CanJoinServer(serverUrl, errOut)) return false;
    auto& st = SyncState::Instance();
    st.Load();
    if (!st.EnsureIdentity()) {
        errOut = "keygen failed";
        return false;
    }
    // Claim first — we don't know ns/secret yet
    std::string ticket;
#ifdef OTERM_APPLE_IAP
    ticket = License::Instance().SandboxTicket();
#endif
    SyncCloud claim(serverUrl, "", "", ticket);
    std::string payload;
    if (!claim.ClaimPairCode(code, payload)) {
        errOut = claim.LastHttpStatus() == 404 ? "invalid code" : "network error";
        return false;
    }
    json p;
    try { p = json::parse(payload); } catch (...) {
        errOut = "bad pairing payload";
        return false;
    }
    std::string ns = p.value("ns", "");
    std::string secret = p.value("secret", "");
    std::string founderFp = p.value("founder_fp", "");
    if (ns.empty() || secret.empty() || founderFp.empty()) {
        errOut = "incomplete pairing payload";
        return false;
    }
    if (!st.Join(serverUrl, ns, secret, founderFp)) {
        errOut = "cannot save state";
        return false;
    }
    RequestSync();   // pull members → register our pending pubkey → wait for endorsement
    return true;
}

bool SyncEngine::LeaveSpace() {
    Shutdown();
    m_members = SyncMembers();
    SyncState::Instance().Leave();
    m_store.reset();
    return true;
}

bool SyncEngine::CreatePairCode(std::string& codeOut) {
    if (!EnsureStore()) return false;
    auto& st = SyncState::Instance();
    json payload = {
        {"ns", st.Ns()},
        {"secret", st.Secret()},
        {"founder_fp", st.FounderFp()},
        {"inviter_pubkey", st.PublicB64()},
        {"server", st.Server()},
    };
    return m_store->CreatePairCode(payload.dump(), codeOut);
}

bool SyncEngine::RemoveMember(const std::string& pubkeyB64) {
    auto& st = SyncState::Instance();
    if (pubkeyB64 == st.PublicB64()) return false; // can't kick self
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        if (!m_members.Remove(pubkeyB64)) return false;
    }
    std::string err;
    if (!EnsureStore() || !PushMembers(err)) return false;
    MarkDirty();
    return true;
}

// ---------- worker ----------

bool SyncEngine::EnsureStore() {
    auto& st = SyncState::Instance();
    if (!st.Joined()) return false;
    std::lock_guard<std::mutex> lk(m_storeMtx);
    if (st.Sandbox()) {
#ifdef OTERM_APPLE_IAP
        if (st.Server() != kAccountOrigin || License::Instance().SandboxTicket().empty()) return false;
#else
        return false;
#endif
    }
    if (!m_store) {
        m_store = std::make_unique<SyncCloud>(st.Server(), st.Ns(), st.Secret(),
                                            st.Sandbox() ? "SB-" : License::Instance().Key());
    }
    return true;
}

void SyncEngine::WorkerMain() {
    for (;;) {
        std::unique_lock<std::mutex> lk(m_mutex);
        m_cv.wait(lk, [&] { return !m_running || m_syncRequested; });
        if (!m_running) return;
        m_syncRequested = false;
        bool push = m_forcePush || m_dirty;
        m_forcePush = false;
        m_syncing = true;
        lk.unlock();

        std::string err;
        bool ok = FullSync(err);

        lk.lock();
        m_syncing = false;
        lk.unlock();
        m_cv.notify_all();   // wake Flush() waiters
        lk.lock();
        if (ok) {
            m_dirty = false;
            m_lastError.clear();
            m_lastSyncAt = (long)time(nullptr);
            SyncState::Instance().SetLastSyncAt(m_lastSyncAt);
            SyncState::Instance().Save();
        } else {
            m_lastError = err;
            if (push) m_dirty = true; // retry on next request
        }
    }
}

void SyncEngine::EnsureWorker() {
    if (m_running) return;
    m_running = true;
    m_worker = std::thread(&SyncEngine::WorkerMain, this);
}

bool SyncEngine::FullSync(std::string& errOut) {
    if (!EnsureStore()) {
        errOut = "not joined";
        return false;
    }
    // Pull members first — endorsement may unblock pending devices
    if (!PullMembers(errOut)) return false;

    // Register ourselves if missing (join flow)
    auto& st = SyncState::Instance();
    bool pushedKeys = false;
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        if (!m_members.Find(st.PublicB64())) {
            m_members.AddPending(st.PublicB64(), st.DeviceName(),
                                 (long)time(nullptr), st.PrivatePem());
            pushedKeys = true;
        }
    }

    // Read current manifest (rollback floor + expected version for write)
    SyncManifest manifest;
    std::string manifestBody;
    bool haveManifest = m_store->GetManifest(manifestBody) &&
                        manifest.Parse(manifestBody);
    if (haveManifest && manifest.version < st.FloorVersion()) {
        errOut = "manifest rollback rejected";
        return false;
    }

    // Pull + merge + push each data object
    bool anyPushed = pushedKeys;
    for (const char* name : {kObjDevices, kObjSettings}) {
        json remote;
        if (!PullObject(name, remote, errOut)) {
            if (m_store->NotFound()) {
                remote = json::object();
            } else {
                return false;
            }
        }
        json merged;
        if (std::string(name) == kObjDevices) {
            if (!MergeDevices(remote)) return false;
            merged = LocalDevicesPayload();
        } else {
            if (!MergeSettings(remote)) return false;
            merged = LocalSettingsPayload();
        }
        // push if local changed or remote payload differs from merged result
        bool remoteDiffers = remote.is_object() && remote.dump() != merged.dump();
        if (m_dirty || remote.is_null() || remoteDiffers) {
            if (!PushObject(name, merged, errOut)) return false;
            anyPushed = true;
            long now = (long)time(nullptr);
            long objVer = 1;
            if (const SyncObjectMeta* m = manifest.Get(name)) objVer = m->version + 1;
            manifest.Set(name, objVer, CryptoUtils::Sha256Hex(merged.dump()), now);
        }
    }
    if (pushedKeys) {
        if (!PushMembers(errOut)) return false;
        long objVer = 1;
        if (const SyncObjectMeta* m = manifest.Get(kObjKeys)) objVer = m->version + 1;
        std::string membersBody;
        {
            std::lock_guard<std::mutex> lk(m_membersMtx);
            membersBody = m_members.Serialize();
        }
        manifest.Set(kObjKeys, objVer, CryptoUtils::Sha256Hex(membersBody),
                     (long)time(nullptr));
    }

    // Bump + write manifest (optimistic concurrency)
    if (anyPushed) {
        long expected = haveManifest ? manifest.version : -1;
        manifest.version = expected + 1;
        if (!PushManifest(json::parse(manifest.Serialize()),
                          haveManifest ? std::to_string(expected) : "none",
                          errOut)) {
            if (m_store->Conflict()) {
                return FullSync(errOut); // someone pushed first: redo once
            }
            return false;
        }
        st.SetFloorVersion(manifest.version);
        st.SetLastManifestBody(manifest.Serialize());
    }
    return true;
}

// ---------- members ----------

bool SyncEngine::PullMembers(std::string& errOut) {
    std::string body;
    if (!m_store->GetObject(kObjKeys, body)) {
        if (m_store->NotFound()) {
            return true; // empty table is fine (fresh space)
        }
        errOut = m_store->LastError();
        return false;
    }
    SyncMembers remote;
    remote.SetNs(SyncState::Instance().Ns());
    if (!remote.Parse(body)) {
        errOut = "bad members object";
        return false;
    }
    if (!remote.Validate(SyncState::Instance().FounderFp())) {
        errOut = "members table rejected";
        return false;
    }

    // Endorse pending entries — v1 auto-endorses (the pairing code is
    // already the out-of-band approval). A manual-approve mode can be
    // layered on later.
    auto& st = SyncState::Instance();
    bool endorsedAny = false;
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        m_members = remote;
        for (const auto* m : m_members.Pending()) {
            if (m->pubkey == st.PublicB64()) continue; // can't self-endorse
            std::string pk = m->pubkey;
            if (m_members.Endorse(pk, st.PublicB64(), st.PrivatePem())) {
                endorsedAny = true;
                if (OnMemberJoined) OnMemberJoined(m->name);
            }
        }
    }
    if (endorsedAny) return PushMembers(errOut);
    return true;
}

bool SyncEngine::PushMembers(std::string& errOut) {
    std::string body;
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        body = m_members.Serialize();
    }
    return PushObject(kObjKeys, json::parse(body), errOut);
}

// ---------- objects ----------

std::string SyncEngine::SealData(const json& data) {
    auto& st = SyncState::Instance();
    // sign-then-encrypt payload
    json payload = {
        {"data", data},
        {"sender_pubkey", st.PublicB64()},
    };
    std::string dataStr = data.dump();
    payload["sender_sig"] = CryptoUtils::RsaSignPss(st.PrivatePem(), dataStr);
    if (payload["sender_sig"].get<std::string>().empty()) return "";

    std::string K = CryptoUtils::RandomBytes(32);
    std::string ct = CryptoUtils::AesGcmEncrypt(K, payload.dump());
    if (ct.empty()) return "";

    json obj;
    obj["ciphertext"] = CryptoUtils::Base64Encode(ct);
    obj["updated_at"] = (long)time(nullptr);
    obj["wrapped_ks"] = json::object();
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        for (const auto* m : m_members.Valid()) {
            std::string wrapped = CryptoUtils::RsaEncryptOaep(
                CryptoUtils::Base64Decode(m->pubkey), K);
            if (wrapped.empty()) return "";
            obj["wrapped_ks"][CryptoUtils::PubkeyFingerprint(
                CryptoUtils::Base64Decode(m->pubkey))] = wrapped;
        }
    }
    return obj.dump();
}

bool SyncEngine::OpenData(const std::string& objBody, json& dataOut,
                          std::string& senderFpOut) {
    auto& st = SyncState::Instance();
    json obj;
    try { obj = json::parse(objBody); } catch (...) { return false; }

    std::string fp = st.Fingerprint();
    if (!obj.contains("wrapped_ks") ||
        !obj["wrapped_ks"].contains(fp)) {
        return false; // nothing wrapped for us
    }
    std::string K;
    if (!CryptoUtils::RsaDecryptOaep(st.PrivatePem(),
                                   obj["wrapped_ks"][fp].get<std::string>(),
                                   K)) {
        return false;
    }
    std::string payloadStr;
    if (!CryptoUtils::AesGcmDecrypt(K,
            CryptoUtils::Base64Decode(obj.value("ciphertext", "")),
            payloadStr)) {
        return false;
    }
    json payload;
    try { payload = json::parse(payloadStr); } catch (...) { return false; }

    std::string senderPub = payload.value("sender_pubkey", "");
    std::string sig = payload.value("sender_sig", "");
    std::string dataStr = payload["data"].dump();
    if (senderPub.empty() || sig.empty()) return false;
    std::string senderDer = CryptoUtils::Base64Decode(senderPub);
    if (senderDer.empty() ||
        !CryptoUtils::RsaVerifyPss(senderDer, dataStr, sig)) {
        return false;
    }
    // sender must be a current valid member
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        if (!m_members.IsValid(senderPub)) return false;
    }

    senderFpOut = CryptoUtils::PubkeyFingerprint(senderDer);
    dataOut = payload["data"];
    return true;
}

bool SyncEngine::PullObject(const std::string& name, json& dataOut,
                            std::string& errOut) {
    std::string body;
    if (!m_store->GetObject(name, body)) {
        errOut = m_store->LastError();
        return false;
    }
    std::string senderFp;
    if (!OpenData(body, dataOut, senderFp)) {
        errOut = "decrypt/verify failed";
        return false;
    }
    return true;
}

bool SyncEngine::PushObject(const std::string& name, const json& data,
                            std::string& errOut) {
    // keys = public members table (plaintext by design);
    // devices/settings = hybrid-encrypted ciphertext
    std::string sealed;
    if (name == kObjKeys) {
        sealed = data.dump();
    } else {
        sealed = SealData(data);
        if (sealed.empty()) {
            errOut = "encrypt failed";
            return false;
        }
    }
    if (!m_store->PutObject(name, sealed)) {
        errOut = m_store->LastError();
        return false;
    }
    return true;
}

bool SyncEngine::PushManifest(const json& manifestBody,
                            const std::string& expected,
                            std::string& errOut) {
    if (!m_store->PutManifest(manifestBody.dump(), expected)) {
        errOut = m_store->Conflict() ? "version_conflict" : m_store->LastError();
        return false;
    }
    return true;
}

// ---------- merge ----------

json SyncEngine::LocalDevicesPayload() const {
    auto devices = DeviceConfig::LoadFromFile();
    json arr = json::array();
    for (const auto& d : devices) {
        arr.push_back({
            {"id", d.id}, {"name", d.name}, {"username", d.username},
            {"group", d.group}, {"address", d.address}, {"port", d.port},
            {"authType", d.auth_method}, {"password", d.password},
            {"modified_at", d.modified_at}
        });
    }
    json tomb = json::object();
    for (const auto& [id, ts] : SyncState::Instance().Tombstones()) {
        tomb[id] = ts;
    }
    return {{"devices", arr}, {"deleted", tomb}};
}

json SyncEngine::LocalSettingsPayload() const {
    return {
        {"theme", GlobalConfig::GetThemeName()},
        {"fontName", GlobalConfig::GetFontName()},
        {"fontSize", GlobalConfig::GetFontSize()},
    };
}

bool SyncEngine::MergeDevices(const json& remoteData) {
    if (!remoteData.contains("devices")) return true;
    auto& st = SyncState::Instance();

    // index remote entries + remote tombstones
    std::map<std::string, json> remote;
    for (const auto& e : remoteData["devices"]) {
        remote[e.value("id", "")] = e;
    }
    std::map<std::string, long> remoteDeleted;
    if (remoteData.contains("deleted")) {
        for (auto& [id, ts] : remoteData["deleted"].items()) {
            remoteDeleted[id] = ts.get<long>();
        }
    }

    auto local = DeviceConfig::LoadFromFile();
    bool changed = false;

    for (const auto& [id, re] : remote) {
        long rTs = re.value("modified_at", 0L);
        long rDel = remoteDeleted.count(id) ? remoteDeleted[id] : 0;
        if (st.TombstoneAt(id) > rTs) continue; // our delete is newer → keep gone
        if (rDel > 0 && rDel >= rTs) continue;  // remote delete newer
        auto it = std::find_if(local.begin(), local.end(),
                               [&](const DeviceConfig& d) { return d.id == id; });
        if (it == local.end() || it->modified_at < rTs) {
            DeviceConfig d;
            d.id = id;
            d.name = re.value("name", "");
            d.username = re.value("username", "");
            d.group = re.value("group", "");
            d.address = re.value("address", "");
            d.port = re.value("port", "22");
            d.auth_method = re.value("authType", "password");
            d.password = re.value("password", "");
            d.modified_at = rTs;
            if (it == local.end()) local.push_back(d);
            else *it = d;
            changed = true;
        }
    }
    // apply remote tombstones to local entries
    for (const auto& [id, rDel] : remoteDeleted) {
        st.MarkDeleted(id, rDel);
    }
    local.erase(std::remove_if(local.begin(), local.end(),
        [&](const DeviceConfig& d) {
            return st.Tombstoned(d.id) &&
                   st.TombstoneAt(d.id) >= d.modified_at;
        }), local.end());

    st.PruneTombstones(kTombstoneKeepSeconds);
    st.Save();
    if (changed) {
        DeviceConfig::SaveToFile(local);
        if (OnDevicesChanged) OnDevicesChanged();
    }
    return true;
}

bool SyncEngine::MergeSettings(const json& remoteData) {
    if (remoteData.empty() || !remoteData.contains("theme")) return true;
    // last-write-wins whole object — compare remote updated_at via caller;
    // simplest deterministic rule: remote wins when it exists.
    bool changed = false;
    std::string theme = remoteData.value("theme", "");
    if (!theme.empty() && theme != GlobalConfig::GetThemeName()) {
        GlobalConfig::SetThemeName(theme);
        changed = true;
    }
    std::string fontName = remoteData.value("fontName", "");
    if (!fontName.empty() && fontName != GlobalConfig::GetFontName()) {
        GlobalConfig::SetFontName(fontName);
        changed = true;
    }
    int fontSize = remoteData.value("fontSize", 0);
    if (fontSize > 0 && fontSize != GlobalConfig::GetFontSize()) {
        GlobalConfig::SetFontSize(fontSize);
        changed = true;
    }
    if (changed) {
        GlobalConfig::SaveSettings();
        if (OnSettingsChanged) OnSettingsChanged();
    }
    return true;
}
