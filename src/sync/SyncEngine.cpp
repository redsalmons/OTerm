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

void SyncEngine::RequestSync(bool forcePush) {
    {
        std::lock_guard<std::mutex> lk(m_mutex);
        EnsureWorker();
        m_syncRequested = true;
        m_forcePush = m_forcePush || forcePush;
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

bool SyncEngine::EnrollAccount(const std::string& serverUrl,
                               const std::string& ns,
                               const std::string& secret, bool sandbox,
                               std::string& errOut) {
    if (ns.size() != 32 || secret.empty()) {
        errOut = "bad enrollment response";
        return false;
    }
    auto& st = SyncState::Instance();
    st.Load();
    if (st.Joined()) {
        if (st.Ns() == ns && st.Server() == serverUrl) {
            RequestSync();
            return true;
        }
        LeaveSpace(); // the account supersedes any previous membership
    }
    if (!st.EnsureIdentity()) {
        errOut = "keygen failed";
        return false;
    }

    SyncCloud probe(serverUrl, ns, secret,
                    sandbox ? "SB-" : License::Instance().Key());
    std::string keysBody;
    if (!probe.GetObject(kObjKeys, keysBody)) {
        if (!probe.NotFound()) {
            errOut = "connect failed";
            return false;
        }
        // Fresh space — this device founds it.
        if (!st.Join(serverUrl, ns, secret, st.Fingerprint(), sandbox)) {
            errOut = "cannot save state";
            return false;
        }
        {
            std::lock_guard<std::mutex> lk(m_membersMtx);
            m_members.SetNs(ns);
            m_members.AddFounder(st.PublicB64(), st.DeviceName(),
                                 (long)time(nullptr), st.PrivatePem());
        }
        m_store.reset();
        if (!EnsureStore()) {
            errOut = "connect failed";
            return false;
        }
        if (!PushObject(kObjKeys, json::parse(m_members.Serialize()), errOut))
            return false;
        SyncManifest mf;
        mf.version = 1;
        mf.Set(kObjKeys, 1, CryptoUtils::Sha256Hex(m_members.Serialize()),
               (long)time(nullptr));
        if (!PushManifest(json::parse(mf.Serialize()), "none", errOut))
            return false;
        RequestSync();
        return true;
    }

    // Existing space — the trust anchor is the founder entry in the keys
    // table itself (account enrollment replaced the out-of-band channel).
    SyncMembers remote;
    remote.SetNs(ns);
    if (!remote.Parse(keysBody)) {
        errOut = "bad members object";
        return false;
    }
    const SyncMember* founder = nullptr;
    for (const auto& m : remote.All())
        if (m.founder) { founder = &m; break; }
    if (!founder || !remote.Validate(CryptoUtils::PubkeyFingerprint(
                        CryptoUtils::Base64Decode(founder->pubkey)))) {
        errOut = "members table rejected";
        return false;
    }
    if (!st.Join(serverUrl, ns, secret,
                 CryptoUtils::PubkeyFingerprint(
                     CryptoUtils::Base64Decode(founder->pubkey)), sandbox)) {
        errOut = "cannot save state";
        return false;
    }
    // FullSync registers our pubkey as pending; a member must approve it.
    RequestSync();
    return true;
}

bool SyncEngine::LeaveSpace() {
    Shutdown();
    m_members = SyncMembers();
    SyncState::Instance().Leave();
    m_store.reset();
    return true;
}

bool SyncEngine::ApproveMember(const std::string& pubkeyB64) {
    auto& st = SyncState::Instance();
    std::string name;
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        const SyncMember* m = m_members.Find(pubkeyB64);
        if (!m || m->endorsed) return false;
        name = m->name;
        if (!m_members.Endorse(pubkeyB64, st.PublicB64(), st.PrivatePem()))
            return false;
    }
    std::string err;
    if (!EnsureStore() || !PushMembers(err)) return false;
    if (OnMemberJoined) OnMemberJoined(name);
    // Pull fresh (members now include the new device) then repush every
    // object so wrapped_ks covers it — content-equal objects still need
    // a rewrap for the new member to decrypt anything.
    RequestSync(true);
    return true;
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
    // Rewrap objects promptly so the removed member stops decrypting.
    RequestSync(true);
    return true;
}

// ---------- worker ----------

bool SyncEngine::EnsureStore() {
    auto& st = SyncState::Instance();
    if (!st.Joined()) return false;
    std::lock_guard<std::mutex> lk(m_storeMtx);
    if (st.Sandbox() &&
        (st.Server() != kAccountOrigin || License::Instance().SandboxTicket().empty()))
        return false;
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
        bool ok = FullSync(err, push);

        lk.lock();
        m_syncing = false;
        lk.unlock();
        m_cv.notify_all();   // wake Flush() waiters
        lk.lock();
        auto& st = SyncState::Instance();
        if (ok) {
            m_dirty = false;
            m_lastError.clear();
            m_lastSyncAt = (long)time(nullptr);
            st.SetLastSyncAt(m_lastSyncAt);
            st.SetLastError("");
            st.Save();
        } else {
            m_lastError = err;
            // Persist so a wedged/failing sync is diagnosable after the fact
            // — in-memory m_lastError is only visible on the live status line.
            st.SetLastError(err);
            st.Save();
            if (push) m_dirty = true; // retry on next request
        }
    }
}

void SyncEngine::EnsureWorker() {
    if (m_running) return;
    m_running = true;
    m_worker = std::thread(&SyncEngine::WorkerMain, this);
}

bool SyncEngine::FullSync(std::string& errOut, bool forcePush) {
    if (!EnsureStore()) {
        errOut = "not joined";
        return false;
    }
    // Pull members first — endorsement may unblock pending devices
    if (!PullMembers(errOut)) return false;

    // Register ourselves if missing (join flow)
    auto& st = SyncState::Instance();
    {
        std::unique_lock<std::mutex> lk(m_membersMtx);
        if (!m_members.Find(st.PublicB64()))
            m_members.AddPending(st.PublicB64(), st.DeviceName(),
                                 (long)time(nullptr), st.PrivatePem());
        if (!m_members.IsValid(st.PublicB64())) {
            // Pending members cannot decrypt or be wrapped for; push the
            // registration and wait for a valid member's approval.
            lk.unlock();
            PushMembers(errOut);
            return true;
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
    std::set<std::string> validFps;
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        for (const auto* m : m_members.Valid())
            validFps.insert(CryptoUtils::PubkeyFingerprint(
                CryptoUtils::Base64Decode(m->pubkey)));
    }
    bool anyPushed = false;
    for (const char* name : {kObjDevices, kObjSettings}) {
        json remote;
        std::set<std::string> wrappedFps;
        if (!PullObject(name, remote, errOut, &wrappedFps)) {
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
        // push if local changed, remote payload differs from merged result,
        // or wrapped_ks no longer covers exactly the valid members — a
        // device endorsed after the last push cannot decrypt until rewrapped
        bool remoteDiffers = remote.is_object() && remote.dump() != merged.dump();
        if (forcePush || m_dirty || remote.is_null() || remoteDiffers ||
            wrappedFps != validFps) {
            if (!PushObject(name, merged, errOut)) return false;
            anyPushed = true;
            long now = (long)time(nullptr);
            long objVer = 1;
            if (const SyncObjectMeta* m = manifest.Get(name)) objVer = m->version + 1;
            manifest.Set(name, objVer, CryptoUtils::Sha256Hex(merged.dump()), now);
        }
    }
    // Bump + write manifest (optimistic concurrency)
    if (anyPushed) {
        long expected = haveManifest ? manifest.version : -1;
        manifest.version = expected + 1;
        if (!PushManifest(json::parse(manifest.Serialize()),
                          haveManifest ? std::to_string(expected) : "none",
                          errOut)) {
            if (m_store->Conflict()) {
                return FullSync(errOut, forcePush); // someone pushed first: redo once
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

    // Pending members stay pending until a valid member approves them in
    // the UI (ApproveMember) — endorsement is the anti-injection gate.
    {
        std::lock_guard<std::mutex> lk(m_membersMtx);
        m_members = remote;
    }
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
                          std::string& senderFpOut,
                          std::set<std::string>* wrappedFpsOut) {
    auto& st = SyncState::Instance();
    json obj;
    try { obj = json::parse(objBody); } catch (...) { return false; }

    if (wrappedFpsOut && obj.contains("wrapped_ks")) {
        for (const auto& [k, v] : obj["wrapped_ks"].items())
            wrappedFpsOut->insert(k);
    }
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
                            std::string& errOut,
                            std::set<std::string>* wrappedFpsOut) {
    std::string body;
    if (!m_store->GetObject(name, body)) {
        errOut = m_store->LastError();
        return false;
    }
    std::string senderFp;
    if (!OpenData(body, dataOut, senderFp, wrappedFpsOut)) {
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
    const size_t countBeforeErase = local.size();
    local.erase(std::remove_if(local.begin(), local.end(),
        [&](const DeviceConfig& d) {
            return st.Tombstoned(d.id) &&
                   st.TombstoneAt(d.id) >= d.modified_at;
        }), local.end());
    if (local.size() != countBeforeErase) {
        changed = true;
    }

    st.PruneTombstones(kTombstoneKeepSeconds);
    st.Save();
    if (changed) {
        DeviceConfig::SaveToFile(local, false);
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
