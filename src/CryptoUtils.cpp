#include "CryptoUtils.h"

#include <openssl/evp.h>
#include <openssl/aes.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <openssl/err.h>
#include "GlobalConfig.h"

#include <cstring>
#include <random>
#include <memory>

namespace {

struct EvpPkeyDeleter { void operator()(EVP_PKEY* p) const { EVP_PKEY_free(p); } };
struct EvpPkeyCtxDeleter { void operator()(EVP_PKEY_CTX* p) const { EVP_PKEY_CTX_free(p); } };
struct EvpCipherCtxDeleter { void operator()(EVP_CIPHER_CTX* p) const { EVP_CIPHER_CTX_free(p); } };
struct EvpMdCtxDeleter { void operator()(EVP_MD_CTX* p) const { EVP_MD_CTX_free(p); } };
struct BioDeleter { void operator()(BIO* p) const { BIO_free(p); } };

using EvpPkey = std::unique_ptr<EVP_PKEY, EvpPkeyDeleter>;
using EvpPkeyCtx = std::unique_ptr<EVP_PKEY_CTX, EvpPkeyCtxDeleter>;
using EvpCipherCtx = std::unique_ptr<EVP_CIPHER_CTX, EvpCipherCtxDeleter>;
using EvpMdCtx = std::unique_ptr<EVP_MD_CTX, EvpMdCtxDeleter>;
using Bio = std::unique_ptr<BIO, BioDeleter>;

std::string derive_key_md5(const std::string& password, const unsigned char* salt) {
    // Legacy v1 derivation (MD5) for the old AES-CBC format
    std::string salted = password + std::string((const char*)salt, 8);
    return GlobalConfig::ComputeMD5(salted);
}

std::string derive_key_pbkdf2(const std::string& password,
                              const unsigned char* salt, size_t saltLen) {
    std::string key(32, '\0');
    PKCS5_PBKDF2_HMAC(password.data(), (int)password.size(),
                      salt, (int)saltLen, 100000, EVP_sha256(),
                      32, (unsigned char*)key.data());
    return key;
}

EvpPkey LoadPrivateKey(const std::string& private_pem) {
    Bio bio(BIO_new_mem_buf(private_pem.data(), (int)private_pem.size()));
    if (!bio) return nullptr;
    return EvpPkey(PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr));
}

EvpPkey LoadPublicKeyDer(const std::string& public_der) {
    Bio bio(BIO_new_mem_buf(public_der.data(), (int)public_der.size()));
    if (!bio) return nullptr;
    return EvpPkey(d2i_PUBKEY_bio(bio.get(), nullptr));
}

std::string BioToString(BIO* bio) {
    char* data = nullptr;
    long len = BIO_get_mem_data(bio, &data);
    return len > 0 ? std::string(data, (size_t)len) : std::string();
}

} // namespace

// ---------- random / encoding ----------

void CryptoUtils::FillRandom(unsigned char* buf, size_t n) {
    if (RAND_bytes(buf, (int)n) == 1) return;
    std::random_device rd;
    for (size_t i = 0; i < n; i++) buf[i] = (unsigned char)(rd() & 0xFF);
}

std::string CryptoUtils::RandomBytes(size_t n) {
    std::string out(n, '\0');
    FillRandom((unsigned char*)out.data(), n);
    return out;
}

std::string CryptoUtils::RandomHex(size_t bytes) {
    static const char* hex = "0123456789abcdef";
    std::string raw = RandomBytes(bytes);
    std::string out;
    out.reserve(bytes * 2);
    for (unsigned char c : raw) {
        out += hex[c >> 4];
        out += hex[c & 0x0F];
    }
    return out;
}

std::string CryptoUtils::Base64Encode(const std::string& input) {
    static const std::string chars =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string encoded;
    int val = 0, valb = -6;
    for (unsigned char c : input) {
        val = (val << 8) + c;
        valb += 8;
        while (valb >= 0) {
            encoded.push_back(chars[(val >> valb) & 0x3F]);
            valb -= 6;
        }
    }
    if (valb > -6) {
        encoded.push_back(chars[((val << 8) >> (valb + 8)) & 0x3F]);
    }
    while (encoded.size() % 4) encoded.push_back('=');
    return encoded;
}

std::string CryptoUtils::Base64Decode(const std::string& encoded) {
    static const std::string chars =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string decoded;
    int val = 0, valb = -8;
    for (unsigned char c : encoded) {
        if (c == '=') break;
        if (chars.find(c) == std::string::npos) continue;
        val = (val << 6) + chars.find(c);
        valb += 6;
        if (valb >= 0) {
            decoded.push_back(char((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return decoded;
}

std::string CryptoUtils::Sha256Hex(const std::string& input) {
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256((const unsigned char*)input.data(), input.size(), digest);
    std::string out;
    out.reserve(SHA256_DIGEST_LENGTH * 2);
    static const char* hex = "0123456789abcdef";
    for (int i = 0; i < SHA256_DIGEST_LENGTH; i++) {
        out += hex[digest[i] >> 4];
        out += hex[digest[i] & 0x0F];
    }
    return out;
}

// ---------- AES-256-GCM, raw key ----------

std::string CryptoUtils::AesGcmEncrypt(const std::string& key32,
                                       const std::string& plaintext) {
    if (key32.size() != 32) return "";
    std::string iv = RandomBytes(12);

    EvpCipherCtx ctx(EVP_CIPHER_CTX_new());
    if (!ctx) return "";
    if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr,
                           (const unsigned char*)key32.data(),
                           (const unsigned char*)iv.data()) != 1) {
        return "";
    }
    std::string ct(plaintext.size(), '\0');
    int len = 0, total = 0;
    if (EVP_EncryptUpdate(ctx.get(), (unsigned char*)ct.data(), &len,
                          (const unsigned char*)plaintext.data(),
                          (int)plaintext.size()) != 1) {
        return "";
    }
    total = len;
    if (EVP_EncryptFinal_ex(ctx.get(), (unsigned char*)ct.data() + len, &len) != 1) {
        return "";
    }
    total += len;
    ct.resize(total);

    std::string tag(16, '\0');
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, tag.data()) != 1) {
        return "";
    }
    return iv + ct + tag;
}

bool CryptoUtils::AesGcmDecrypt(const std::string& key32,
                                const std::string& blob,
                                std::string& plaintextOut) {
    const size_t ivLen = 12, tagLen = 16;
    if (key32.size() != 32 || blob.size() < ivLen + tagLen) return false;

    const unsigned char* iv = (const unsigned char*)blob.data();
    const unsigned char* ct = iv + ivLen;
    const size_t ctLen = blob.size() - ivLen - tagLen;
    const unsigned char* tag = ct + ctLen;

    EvpCipherCtx ctx(EVP_CIPHER_CTX_new());
    if (!ctx) return false;
    if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_DecryptInit_ex(ctx.get(), nullptr, nullptr,
                           (const unsigned char*)key32.data(), iv) != 1) {
        return false;
    }
    std::string pt(ctLen, '\0');
    int len = 0, total = 0;
    if (EVP_DecryptUpdate(ctx.get(), (unsigned char*)pt.data(), &len,
                          ct, (int)ctLen) != 1) {
        return false;
    }
    total = len;
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG,
                            (int)tagLen, (void*)tag) != 1 ||
        EVP_DecryptFinal_ex(ctx.get(), (unsigned char*)pt.data() + len, &len) != 1) {
        return false;
    }
    total += len;
    pt.resize(total);
    plaintextOut = std::move(pt);
    return true;
}

// ---------- password-derived AES (v2 GCM / legacy v1 CBC) ----------

std::string CryptoUtils::EncryptAesWithPassword(const std::string& plaintext,
                                              const std::string& password) {
    std::string salt = RandomBytes(16);
    std::string iv = RandomBytes(12);
    std::string key = derive_key_pbkdf2(password,
                                        (const unsigned char*)salt.data(), salt.size());

    EvpCipherCtx ctx(EVP_CIPHER_CTX_new());
    if (!ctx) return "";
    if (EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1 ||
        EVP_EncryptInit_ex(ctx.get(), nullptr, nullptr,
                           (const unsigned char*)key.data(),
                           (const unsigned char*)iv.data()) != 1) {
        return "";
    }
    std::string ct(plaintext.size(), '\0');
    int len = 0, total = 0;
    if (EVP_EncryptUpdate(ctx.get(), (unsigned char*)ct.data(), &len,
                          (const unsigned char*)plaintext.data(),
                          (int)plaintext.size()) != 1) {
        return "";
    }
    total = len;
    if (EVP_EncryptFinal_ex(ctx.get(), (unsigned char*)ct.data() + len, &len) != 1) {
        return "";
    }
    total += len;
    ct.resize(total);

    std::string tag(16, '\0');
    if (EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, tag.data()) != 1) {
        return "";
    }
    return "v2:" + Base64Encode(salt + iv + ct + tag);
}

static std::string decrypt_v2(const std::string& blob, const std::string& password) {
    const size_t saltLen = 16;
    if (blob.size() <= saltLen) return "";
    std::string key = derive_key_pbkdf2(
        password, (const unsigned char*)blob.data(), saltLen);
    std::string pt;
    // Remainder is iv(12)+ct+tag(16), the raw-key AesGcmDecrypt layout
    if (!CryptoUtils::AesGcmDecrypt(key, blob.substr(saltLen), pt)) {
        return "";
    }
    return pt;
}

static std::string decrypt_v1(const std::string& ciphertext, const std::string& password) {
    if (ciphertext.size() < 8 + AES_BLOCK_SIZE) return "";

    unsigned char salt[8], iv[AES_BLOCK_SIZE];
    memcpy(salt, ciphertext.data(), 8);
    memcpy(iv, ciphertext.data() + 8, AES_BLOCK_SIZE);
    std::string actual = ciphertext.substr(8 + AES_BLOCK_SIZE);
    std::string key = derive_key_md5(password, salt);

    EvpCipherCtx ctx(EVP_CIPHER_CTX_new());
    if (!ctx) return "";
    if (EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_cbc(), nullptr,
                           (const unsigned char*)key.c_str(), iv) != 1) {
        return "";
    }
    std::string pt(actual.size() + AES_BLOCK_SIZE, '\0');
    int len = 0, total = 0;
    if (EVP_DecryptUpdate(ctx.get(), (unsigned char*)pt.data(), &len,
                          (const unsigned char*)actual.c_str(),
                          (int)actual.size()) != 1) {
        return "";
    }
    total = len;
    if (EVP_DecryptFinal_ex(ctx.get(), (unsigned char*)pt.data() + len, &len) != 1) {
        return "";
    }
    total += len;
    pt.resize(total);
    return pt;
}

std::string CryptoUtils::DecryptAesWithPassword(const std::string& encoded,
                                              const std::string& password) {
    if (encoded.rfind("v2:", 0) == 0) {
        return decrypt_v2(Base64Decode(encoded.substr(3)), password);
    }
    return decrypt_v1(Base64Decode(encoded), password);
}

// ---------- RSA ----------

bool CryptoUtils::RsaGenerate(RsaKeyPair& out, int bits) {
    if (bits < 2048) return false;

    EvpPkeyCtx ctx(EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr));
    if (!ctx) return false;
    if (EVP_PKEY_keygen_init(ctx.get()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_keygen_bits(ctx.get(), bits) <= 0) {
        return false;
    }
    EVP_PKEY* raw = nullptr;
    if (EVP_PKEY_keygen(ctx.get(), &raw) <= 0) return false;
    EvpPkey pkey(raw);

    Bio privBio(BIO_new(BIO_s_mem()));
    if (!privBio || PEM_write_bio_PrivateKey(privBio.get(), pkey.get(),
                                           nullptr, nullptr, 0, nullptr, nullptr) != 1) {
        return false;
    }
    Bio pubBio(BIO_new(BIO_s_mem()));
    if (!pubBio || i2d_PUBKEY_bio(pubBio.get(), pkey.get()) != 1) {
        return false;
    }
    out.private_pem = BioToString(privBio.get());
    out.public_der = BioToString(pubBio.get());
    return !out.private_pem.empty() && !out.public_der.empty();
}

std::string CryptoUtils::RsaPublicDerFromPrivate(const std::string& private_pem) {
    EvpPkey pkey = LoadPrivateKey(private_pem);
    if (!pkey) return "";
    Bio bio(BIO_new(BIO_s_mem()));
    if (!bio || i2d_PUBKEY_bio(bio.get(), pkey.get()) != 1) return "";
    return BioToString(bio.get());
}

std::string CryptoUtils::PubkeyFingerprint(const std::string& public_der) {
    return Sha256Hex(public_der).substr(0, 32); // 16 bytes of hex chars
}

std::string CryptoUtils::RsaSignPss(const std::string& private_pem,
                                  const std::string& message) {
    EvpPkey pkey = LoadPrivateKey(private_pem);
    if (!pkey) return "";

    EvpMdCtx ctx(EVP_MD_CTX_new());
    if (!ctx) return "";
    EVP_PKEY_CTX* pctx = nullptr;
    if (EVP_DigestSignInit(ctx.get(), &pctx, EVP_sha256(), nullptr, pkey.get()) != 1 ||
        EVP_PKEY_CTX_set_rsa_padding(pctx, RSA_PKCS1_PSS_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_pss_saltlen(pctx, -1) <= 0) {
        return "";
    }
    size_t sigLen = 0;
    if (EVP_DigestSign(ctx.get(), nullptr, &sigLen,
                       (const unsigned char*)message.data(), message.size()) != 1) {
        return "";
    }
    std::string sig(sigLen, '\0');
    if (EVP_DigestSign(ctx.get(), (unsigned char*)sig.data(), &sigLen,
                       (const unsigned char*)message.data(), message.size()) != 1) {
        return "";
    }
    sig.resize(sigLen);
    return Base64Encode(sig);
}

bool CryptoUtils::RsaVerifyPss(const std::string& public_der,
                             const std::string& message,
                             const std::string& signature_b64) {
    EvpPkey pkey = LoadPublicKeyDer(public_der);
    if (!pkey) return false;
    std::string sig = Base64Decode(signature_b64);
    if (sig.empty()) return false;

    EvpMdCtx ctx(EVP_MD_CTX_new());
    if (!ctx) return false;
    EVP_PKEY_CTX* pctx = nullptr;
    if (EVP_DigestVerifyInit(ctx.get(), &pctx, EVP_sha256(), nullptr, pkey.get()) != 1 ||
        EVP_PKEY_CTX_set_rsa_padding(pctx, RSA_PKCS1_PSS_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_pss_saltlen(pctx, -1) <= 0) {
        return false;
    }
    return EVP_DigestVerify(ctx.get(), (const unsigned char*)sig.data(), sig.size(),
                            (const unsigned char*)message.data(), message.size()) == 1;
}

std::string CryptoUtils::RsaEncryptOaep(const std::string& public_der,
                                        const std::string& plaintext) {
    EvpPkey pkey = LoadPublicKeyDer(public_der);
    if (!pkey) return "";

    EvpPkeyCtx ctx(EVP_PKEY_CTX_new(pkey.get(), nullptr));
    if (!ctx) return "";
    if (EVP_PKEY_encrypt_init(ctx.get()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_padding(ctx.get(), RSA_PKCS1_OAEP_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_oaep_md(ctx.get(), EVP_sha256()) <= 0) {
        return "";
    }
    size_t outLen = 0;
    if (EVP_PKEY_encrypt(ctx.get(), nullptr, &outLen,
                         (const unsigned char*)plaintext.data(), plaintext.size()) != 1) {
        return "";
    }
    std::string out(outLen, '\0');
    if (EVP_PKEY_encrypt(ctx.get(), (unsigned char*)out.data(), &outLen,
                         (const unsigned char*)plaintext.data(), plaintext.size()) != 1) {
        return "";
    }
    out.resize(outLen);
    return Base64Encode(out);
}

bool CryptoUtils::RsaDecryptOaep(const std::string& private_pem,
                               const std::string& ciphertext_b64,
                               std::string& plaintextOut) {
    EvpPkey pkey = LoadPrivateKey(private_pem);
    if (!pkey) return false;
    std::string ct = Base64Decode(ciphertext_b64);
    if (ct.empty()) return false;

    EvpPkeyCtx ctx(EVP_PKEY_CTX_new(pkey.get(), nullptr));
    if (!ctx) return false;
    if (EVP_PKEY_decrypt_init(ctx.get()) <= 0 ||
        EVP_PKEY_CTX_set_rsa_padding(ctx.get(), RSA_PKCS1_OAEP_PADDING) <= 0 ||
        EVP_PKEY_CTX_set_rsa_oaep_md(ctx.get(), EVP_sha256()) <= 0) {
        return false;
    }
    size_t outLen = 0;
    if (EVP_PKEY_decrypt(ctx.get(), nullptr, &outLen,
                         (const unsigned char*)ct.data(), ct.size()) != 1) {
        return false;
    }
    std::string out(outLen, '\0');
    if (EVP_PKEY_decrypt(ctx.get(), (unsigned char*)out.data(), &outLen,
                         (const unsigned char*)ct.data(), ct.size()) != 1) {
        return false;
    }
    out.resize(outLen);
    plaintextOut = std::move(out);
    return true;
}

// ---------- Ed25519 ----------

bool CryptoUtils::Ed25519Verify(const std::string& pubkey_raw32,
                                const std::string& message,
                                const std::string& sig64) {
    if (pubkey_raw32.size() != 32 || sig64.size() != 64) return false;
    EvpPkey pkey(EVP_PKEY_new_raw_public_key(
        EVP_PKEY_ED25519, nullptr,
        (const unsigned char*)pubkey_raw32.data(), pubkey_raw32.size()));
    if (!pkey) return false;
    EvpMdCtx ctx(EVP_MD_CTX_new());
    if (!ctx) return false;
    return EVP_DigestVerifyInit(ctx.get(), nullptr, nullptr, nullptr,
                                pkey.get()) == 1 &&
           EVP_DigestVerify(ctx.get(),
                            (const unsigned char*)sig64.data(), sig64.size(),
                            (const unsigned char*)message.data(),
                            message.size()) == 1;
}
