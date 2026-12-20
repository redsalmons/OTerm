#include "SyncMembers.h"
#include "../CryptoUtils.h"

#include <algorithm>

using json = nlohmann::json;

bool SyncMembers::Parse(const std::string& body) {
    m_members.clear();
    try {
        json j = json::parse(body);
        for (const auto& item : j.value("members", json::array())) {
            SyncMember m;
            m.pubkey = item.value("pubkey", "");
            m.name = item.value("name", "");
            m.self_sig = item.value("self_sig", "");
            m.founder = item.value("founder", false);
            m.endorsed_by = item.value("endorsed_by", "");
            m.endorse_sig = item.value("endorse_sig", "");
            m.joined_at = item.value("joined_at", 0L);
            m_members.push_back(std::move(m));
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::string SyncMembers::Serialize() const {
    json j;
    j["members"] = json::array();
    for (const auto& m : m_members) {
        json e = {
            {"pubkey", m.pubkey},
            {"self_sig", m.self_sig},
            {"joined_at", m.joined_at},
        };
        if (!m.name.empty()) e["name"] = m.name;
        if (m.founder) e["founder"] = true;
        if (!m.endorsed_by.empty()) {
            e["endorsed_by"] = m.endorsed_by;
            e["endorse_sig"] = m.endorse_sig;
        }
        j["members"].push_back(e);
    }
    return j.dump(2);
}

std::string SyncMembers::CanonicalSelf(const SyncMember& m) const {
    json j = {{"ns", m_ns}, {"pubkey", m.pubkey}, {"founder", m.founder}};
    return j.dump();
}

std::string SyncMembers::CanonicalEndorse(const SyncMember& m) const {
    json j = {{"ns", m_ns}, {"pubkey", m.pubkey}, {"joined_at", m.joined_at}};
    return j.dump();
}

bool SyncMembers::SignSelf(SyncMember& m, const std::string& privatePem) const {
    m.self_sig = CryptoUtils::RsaSignPss(privatePem, CanonicalSelf(m));
    return !m.self_sig.empty();
}

bool SyncMembers::AddPending(const std::string& pubkeyB64,
                             const std::string& name, long joinedAt,
                             const std::string& selfPrivatePem) {
    if (Find(pubkeyB64)) return false;
    SyncMember m;
    m.pubkey = pubkeyB64;
    m.name = name;
    m.joined_at = joinedAt;
    m.founder = false;
    if (!SignSelf(m, selfPrivatePem)) return false;
    m_members.push_back(std::move(m));
    return true;
}

bool SyncMembers::AddFounder(const std::string& pubkeyB64,
                             const std::string& name, long joinedAt,
                             const std::string& selfPrivatePem) {
    if (Find(pubkeyB64)) return false;
    SyncMember m;
    m.pubkey = pubkeyB64;
    m.name = name;
    m.joined_at = joinedAt;
    m.founder = true;
    if (!SignSelf(m, selfPrivatePem)) return false;
    m_members.push_back(std::move(m));
    return true;
}

bool SyncMembers::Endorse(const std::string& targetPubkeyB64,
                          const std::string& endorserPubkeyB64,
                          const std::string& endorserPrivatePem) {
    SyncMember* target = Find(targetPubkeyB64);
    if (!target) return false;
    target->endorsed_by = endorserPubkeyB64;
    target->endorse_sig = CryptoUtils::RsaSignPss(endorserPrivatePem,
                                                CanonicalEndorse(*target));
    return !target->endorse_sig.empty();
}

bool SyncMembers::Remove(const std::string& pubkeyB64) {
    auto it = std::remove_if(m_members.begin(), m_members.end(),
                             [&](const SyncMember& m) {
                                 return m.pubkey == pubkeyB64;
                             });
    bool removed = it != m_members.end();
    m_members.erase(it, m_members.end());
    return removed;
}

const SyncMember* SyncMembers::Find(const std::string& pubkeyB64) const {
    for (const auto& m : m_members) {
        if (m.pubkey == pubkeyB64) return &m;
    }
    return nullptr;
}

SyncMember* SyncMembers::Find(const std::string& pubkeyB64) {
    for (auto& m : m_members) {
        if (m.pubkey == pubkeyB64) return &m;
    }
    return nullptr;
}

bool SyncMembers::IsValid(const std::string& pubkeyB64) const {
    const SyncMember* m = Find(pubkeyB64);
    return m && m->endorsed;
}

std::vector<const SyncMember*> SyncMembers::Valid() const {
    std::vector<const SyncMember*> out;
    for (const auto& m : m_members) {
        if (m.endorsed) out.push_back(&m);
    }
    return out;
}

std::vector<const SyncMember*> SyncMembers::Pending() const {
    std::vector<const SyncMember*> out;
    for (const auto& m : m_members) {
        if (m.self_valid && !m.endorsed) out.push_back(&m);
    }
    return out;
}

bool SyncMembers::Validate(const std::string& founderFp) {
    // 1) proof of possession on every entry
    for (auto& m : m_members) {
        std::string der = CryptoUtils::Base64Decode(m.pubkey);
        m.self_valid = !der.empty() &&
            CryptoUtils::RsaVerifyPss(der, CanonicalSelf(m), m.self_sig);
    }

    // 2) founder: exactly one flagged entry, self-valid, fingerprint match
    int founders = 0;
    for (auto& m : m_members) {
        if (!m.founder || !m.self_valid) continue;
        founders++;
        std::string der = CryptoUtils::Base64Decode(m.pubkey);
        if (!founderFp.empty() &&
            CryptoUtils::PubkeyFingerprint(der) != founderFp) {
            return false; // rogue founder entry
        }
    }
    if (founders != 1) return false;

    // 3) endorsement chains: founder is the root, resolve to fixpoint
    for (auto& m : m_members) {
        m.endorsed = m.founder && m.self_valid;
    }
    bool changed = true;
    while (changed) {
        changed = false;
        for (auto& m : m_members) {
            if (m.endorsed || !m.self_valid || m.endorsed_by.empty()) continue;
            const SyncMember* e = Find(m.endorsed_by);
            if (!e || !e->endorsed) continue;
            std::string der = CryptoUtils::Base64Decode(e->pubkey);
            if (!der.empty() && CryptoUtils::RsaVerifyPss(
                    der, CanonicalEndorse(m), m.endorse_sig)) {
                m.endorsed = true;
                changed = true;
            }
        }
    }
    return true;
}
