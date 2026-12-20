#pragma once

#include <string>
#include <vector>
#include <nlohmann/json.hpp>

// Member table (the "keys" sync object). Each entry carries the member's
// RSA public key plus signatures:
//   self_sig    — proof-of-possession by the member's own private key
//   endorse_sig — endorsement by an already-valid member
//   founder     — the space creator (exactly one, self-signed root)
//
// Entry states after Validate():
//   self_valid=false            — garbage/tampered entry, ignore entirely
//   self_valid, !endorsed       — pending member (joined, awaiting approval)
//   self_valid, endorsed        — full member, receives encrypted data
struct SyncMember {
    std::string pubkey;        // base64 DER — the identity itself
    std::string name;          // optional display name (may be empty)
    std::string self_sig;      // base64 RSA-PSS over CanonicalSelf()
    bool        founder = false;
    std::string endorsed_by;   // endorser's pubkey b64 ("" if none)
    std::string endorse_sig;   // base64 RSA-PSS over CanonicalEndorse()
    long joined_at = 0;

    bool self_valid = false;   // computed by Validate()
    bool endorsed = false;     // computed by Validate()
};

class SyncMembers {
public:
    void SetNs(const std::string& ns) { m_ns = ns; }

    bool Parse(const std::string& body);
    std::string Serialize() const;

    const std::vector<SyncMember>& All() const { return m_members; }
    std::vector<const SyncMember*> Valid() const;
    std::vector<const SyncMember*> Pending() const;
    bool IsValid(const std::string& pubkeyB64) const;
    const SyncMember* Find(const std::string& pubkeyB64) const;
    SyncMember* Find(const std::string& pubkeyB64);

    // founderFp: fingerprint carried by the pairing payload; empty = skip
    // founder-fingerprint check (e.g. founder verifying its own table).
    // Returns false on a corrupt table (wrong founder, dup founders...).
    bool Validate(const std::string& founderFp);

    // Create a pending (self-signed) entry.
    bool AddPending(const std::string& pubkeyB64, const std::string& name,
                    long joinedAt, const std::string& selfPrivatePem);
    // Mark `pubkeyB64` as the founder entry (self-signed, no endorsement).
    bool AddFounder(const std::string& pubkeyB64, const std::string& name,
                    long joinedAt, const std::string& selfPrivatePem);
    // Sign `target`'s entry with the endorser's private key.
    bool Endorse(const std::string& targetPubkeyB64,
                 const std::string& endorserPubkeyB64,
                 const std::string& endorserPrivatePem);
    bool Remove(const std::string& pubkeyB64);

    // Signature payloads (canonical JSON, bind key material to this ns)
    std::string CanonicalSelf(const SyncMember& m) const;
    std::string CanonicalEndorse(const SyncMember& m) const;

private:
    bool SignSelf(SyncMember& m, const std::string& privatePem) const;

    std::string m_ns;
    std::vector<SyncMember> m_members;
};
