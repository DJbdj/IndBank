#include "services/FieldCrypto.h"

#include "common/Crypto.h"
#include "common/IdentityRules.h"

#include <openssl/evp.h>

#include <cstdlib>
#include <cstring>
#include <mutex>

namespace bank::field {

namespace {

constexpr size_t kKeyLen = 32;
constexpr size_t kIvLen  = 12;
constexpr size_t kTagLen = 16;

struct Keys {
    bool ok = false;
    unsigned char idcard[kKeyLen];
    unsigned char bidx[kKeyLen];
};

bool parseHexKey(const char* env, unsigned char* out)
{
    if (env == nullptr) return false;
    const std::string s(env);
    if (s.size() != kKeyLen * 2) return false;
    for (size_t i = 0; i < kKeyLen; ++i) {
        auto nib = [](char c, int& v) -> bool {
            if (c >= '0' && c <= '9') { v = c - '0'; return true; }
            if (c >= 'a' && c <= 'f') { v = c - 'a' + 10; return true; }
            if (c >= 'A' && c <= 'F') { v = c - 'A' + 10; return true; }
            return false;
        };
        int hi = 0, lo = 0;
        if (!nib(s[i * 2], hi) || !nib(s[i * 2 + 1], lo)) return false;
        out[i] = static_cast<unsigned char>((hi << 4) | lo);
    }
    return true;
}

const Keys& keys()
{
    static Keys k = [] {
        Keys kk;
        kk.ok = parseHexKey(std::getenv("INDBANK_IDCARD_KEY"), kk.idcard) &&
                parseHexKey(std::getenv("INDBANK_BIDX_KEY"), kk.bidx);
        return kk;
    }();
    return k;
}

}  // namespace

bool keysAvailable()
{
    return keys().ok;
}

std::string encryptIdCard(const std::string& plain)
{
    if (!keys().ok || plain.empty()) return "";
    const std::string iv = bank::crypto::randomBytes(kIvLen);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) return "";
    std::string out;
    bool ok = false;
    do {
        if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(kIvLen), nullptr) != 1) break;
        if (EVP_EncryptInit_ex(ctx, nullptr, nullptr, keys().idcard,
                               reinterpret_cast<const unsigned char*>(iv.data())) != 1) break;
        std::string ct(plain.size() + 16, '\0');
        int len = 0;
        if (EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char*>(ct.data()), &len,
                              reinterpret_cast<const unsigned char*>(plain.data()),
                              static_cast<int>(plain.size())) != 1) break;
        int ctLen = len;
        if (EVP_EncryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(ct.data()) + len, &len) != 1) break;
        ctLen += len;
        unsigned char tag[kTagLen];
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, static_cast<int>(kTagLen), tag) != 1) break;
        out = iv + ct.substr(0, static_cast<size_t>(ctLen)) +
              std::string(reinterpret_cast<char*>(tag), kTagLen);
        ok = true;
    } while (false);
    EVP_CIPHER_CTX_free(ctx);
    return ok ? out : "";
}

std::string decryptIdCard(const std::string& cipher)
{
    if (!keys().ok || cipher.size() < kIvLen + kTagLen + 1) return "";
    const std::string iv = cipher.substr(0, kIvLen);
    const std::string tag = cipher.substr(cipher.size() - kTagLen);
    const std::string ct = cipher.substr(kIvLen, cipher.size() - kIvLen - kTagLen);

    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (ctx == nullptr) return "";
    std::string out;
    bool ok = false;
    do {
        if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) break;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, static_cast<int>(kIvLen), nullptr) != 1) break;
        if (EVP_DecryptInit_ex(ctx, nullptr, nullptr, keys().idcard,
                               reinterpret_cast<const unsigned char*>(iv.data())) != 1) break;
        std::string pt(ct.size() + 16, '\0');
        int len = 0;
        if (EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(pt.data()), &len,
                              reinterpret_cast<const unsigned char*>(ct.data()),
                              static_cast<int>(ct.size())) != 1) break;
        int ptLen = len;
        if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, static_cast<int>(kTagLen),
                                const_cast<char*>(tag.data())) != 1) break;
        // 认证失败（含 seed 占位密文）返回 0 → 空串，调用方降级展示
        if (EVP_DecryptFinal_ex(ctx, reinterpret_cast<unsigned char*>(pt.data()) + len, &len) != 1) break;
        ptLen += len;
        out = pt.substr(0, static_cast<size_t>(ptLen));
        ok = true;
    } while (false);
    EVP_CIPHER_CTX_free(ctx);
    return ok ? out : "";
}

std::string blindIndex(const std::string& idCard)
{
    if (!keys().ok) return "";
    const std::string normalized = identity::normalizeIdCard(idCard);
    if (normalized.empty()) return "";
    return bank::crypto::hmacSha256Hex(
        std::string(reinterpret_cast<const char*>(keys().bidx), kKeyLen), normalized);
}

}  // namespace bank::field