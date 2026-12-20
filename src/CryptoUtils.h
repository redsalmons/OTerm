#pragma once

#include <string>

// Shared cryptographic primitives (OpenSSL). Used by DeviceConfig
// (credential storage) and the sync module (E2E encrypted sync).
// All functions are self-contained; callers own the returned buffers.
namespace CryptoUtils {

// ---------- random / encoding ----------
std::string RandomBytes(size_t n);
void        FillRandom(unsigned char* buf, size_t n);
std::string RandomHex(size_t bytes);         // lowercase hex, 2*n chars

std::string Base64Encode(const std::string& input);
std::string Base64Decode(const std::string& encoded);

std::string Sha256Hex(const std::string& input);

// ---------- AES-256-GCM, raw 32-byte key ----------
// Blob layout: iv(12) + ciphertext + tag(16).
std::string AesGcmEncrypt(const std::string& key32,
                          const std::string& plaintext);
bool        AesGcmDecrypt(const std::string& key32,
                          const std::string& blob,
                          std::string& plaintextOut);

// ---------- password-derived AES (oc.json credential format) ----------
// "v2:" + b64( salt16 + iv12 + ct + tag16 ), PBKDF2-HMAC-SHA256, AES-256-GCM.
// Decrypt also accepts the legacy v1 AES-256-CBC/MD5 format.
std::string EncryptAesWithPassword(const std::string& plaintext,
                                   const std::string& password);
std::string DecryptAesWithPassword(const std::string& encoded,
                                   const std::string& password);

// ---------- RSA ----------
struct RsaKeyPair {
    std::string private_pem;   // unencrypted PKCS#8 PEM (protect at rest!)
    std::string public_der;    // SubjectPublicKeyInfo DER bytes
};

// bits: 2048 or 3072. Returns false on failure.
bool RsaGenerate(RsaKeyPair& out, int bits = 3072);

// Public key DER extracted from a private PEM.
std::string RsaPublicDerFromPrivate(const std::string& private_pem);

// Device fingerprint: first 16 bytes of SHA-256(pubkey DER) as hex.
std::string PubkeyFingerprint(const std::string& public_der);

// RSA-PSS over SHA-256(message). Signature returned as base64; "" on failure.
std::string RsaSignPss(const std::string& private_pem,
                       const std::string& message);
bool        RsaVerifyPss(const std::string& public_der,
                         const std::string& message,
                         const std::string& signature_b64);

// RSA-OAEP-SHA256 wrap. For key material only (K <= ~350B at 3072).
// Returns base64 ciphertext; "" on failure.
std::string RsaEncryptOaep(const std::string& public_der,
                           const std::string& plaintext);
bool        RsaDecryptOaep(const std::string& private_pem,
                           const std::string& ciphertext_b64,
                           std::string& plaintextOut);

// ---------- Ed25519 ----------
// One-shot verify. pubkey: raw 32 bytes, sig: 64 bytes.
bool Ed25519Verify(const std::string& pubkey_raw32,
                   const std::string& message,
                   const std::string& sig64);

} // namespace CryptoUtils
