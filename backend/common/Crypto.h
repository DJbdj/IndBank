#pragma once

// =====================================================================
// 密码学原语（B3 公共底座）：SHA-256 / HMAC-SHA256 / CSPRNG 令牌 / UUIDv4
// 全部走 OpenSSL（Drogon 已链接 libssl/libcrypto，不新增动态依赖）。
// 用途：
//   - 会话令牌：randomTokenBase64Url(32) = 256 位随机数（报告 8.2.3）
//   - 令牌落库：sha256Hex(token) → user_session.token_hash CHAR(64)
//   - 幂等摘要：sha256Hex(请求体规范化 JSON) → idempotency_key.request_digest
//   - 身份证盲索引（D2，B4 使用）：hmacSha256Hex(key, 明文)
// =====================================================================

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace bank::crypto {

namespace detail {

inline std::string toHex(const unsigned char* data, unsigned int len)
{
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.resize(static_cast<size_t>(len) * 2);
    for (unsigned int i = 0; i < len; ++i) {
        out[static_cast<size_t>(i) * 2]     = kHex[data[i] >> 4];
        out[static_cast<size_t>(i) * 2 + 1] = kHex[data[i] & 0x0F];
    }
    return out;
}

}  // namespace detail

// 二进制 → hex（密文入 JSON 摘要等场景）
inline std::string toHex(std::string_view binary)
{
    return detail::toHex(reinterpret_cast<const unsigned char*>(binary.data()),
                         static_cast<unsigned int>(binary.size()));
}

inline std::string sha256Hex(std::string_view data)
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int mdLen = 0;
    if (EVP_Digest(data.data(), data.size(), md, &mdLen, EVP_sha256(), nullptr) != 1)
        throw std::runtime_error("SHA-256 computation failed");
    return detail::toHex(md, mdLen);
}

inline std::string hmacSha256Hex(std::string_view key, std::string_view data)
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int mdLen = 0;
    if (HMAC(EVP_sha256(),
             key.data(), static_cast<int>(key.size()),
             reinterpret_cast<const unsigned char*>(data.data()), data.size(),
             md, &mdLen) == nullptr)
        throw std::runtime_error("HMAC-SHA256 computation failed");
    return detail::toHex(md, mdLen);
}

// 密码学安全随机字节（RAND_bytes 失败即抛异常，绝不退化为弱随机）
inline std::string randomBytes(size_t n)
{
    std::string buf(n, '\0');
    if (RAND_bytes(reinterpret_cast<unsigned char*>(buf.data()),
                   static_cast<int>(n)) != 1)
        throw std::runtime_error("CSPRNG unavailable");
    return buf;
}

// Base64URL（无填充）编码的随机令牌。bytes=32 → 256 位（报告 8.2.3）
inline std::string randomTokenBase64Url(size_t bytes = 32)
{
    static const char* kAlphabet =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    const std::string raw = randomBytes(bytes);
    std::string out;
    out.reserve((bytes * 4 + 2) / 3);
    size_t i = 0;
    while (i + 2 < raw.size()) {
        uint32_t v = (static_cast<unsigned char>(raw[i]) << 16) |
                     (static_cast<unsigned char>(raw[i + 1]) << 8) |
                     static_cast<unsigned char>(raw[i + 2]);
        out.push_back(kAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kAlphabet[(v >> 12) & 0x3F]);
        out.push_back(kAlphabet[(v >> 6) & 0x3F]);
        out.push_back(kAlphabet[v & 0x3F]);
        i += 3;
    }
    const size_t rem = raw.size() - i;
    if (rem == 1) {
        uint32_t v = static_cast<unsigned char>(raw[i]) << 16;
        out.push_back(kAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kAlphabet[(v >> 12) & 0x3F]);
    } else if (rem == 2) {
        uint32_t v = (static_cast<unsigned char>(raw[i]) << 16) |
                     (static_cast<unsigned char>(raw[i + 1]) << 8);
        out.push_back(kAlphabet[(v >> 18) & 0x3F]);
        out.push_back(kAlphabet[(v >> 12) & 0x3F]);
        out.push_back(kAlphabet[(v >> 6) & 0x3F]);
    }
    return out;
}

// UUIDv4（对外资源标识 D4；幂等键 DI-16；request_id §10.2）
inline std::string uuidV4()
{
    const std::string b = randomBytes(16);
    unsigned char u[16];
    for (int i = 0; i < 16; ++i) u[i] = static_cast<unsigned char>(b[static_cast<size_t>(i)]);
    u[6] = static_cast<unsigned char>((u[6] & 0x0F) | 0x40);  // version 4
    u[8] = static_cast<unsigned char>((u[8] & 0x3F) | 0x80);  // variant 10
    static const char* kHex = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (int i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
        out.push_back(kHex[u[i] >> 4]);
        out.push_back(kHex[u[i] & 0x0F]);
    }
    return out;
}

// 常数时间比较（哈希校验结果比较，防时序侧信道）
inline bool constantTimeEquals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    return CRYPTO_memcmp(a.data(), b.data(), a.size()) == 0;
}

// 密码学安全随机数字串（用于模拟手机验证码，拒绝采样消除模偏差）
inline std::string randomDigits(size_t n = 6)
{
    std::string out;
    out.reserve(n);
    while (out.size() < n) {
        const std::string buf = randomBytes(n * 2);
        for (char ch : buf) {
            const unsigned char b = static_cast<unsigned char>(ch);
            if (b >= 250) continue;  // 250 是 10 的倍数，避免模偏差
            out.push_back(static_cast<char>('0' + (b % 10)));
            if (out.size() == n) break;
        }
    }
    return out;
}

}  // namespace bank::crypto