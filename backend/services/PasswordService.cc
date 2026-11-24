#include "services/PasswordService.h"

#include "common/Crypto.h"

#ifdef INDBANK_HAVE_ARGON2
#include <argon2.h>
#endif
#ifdef INDBANK_HAVE_CRYPT
#include <crypt.h>
#endif

#include <cstring>

namespace bank::security {

namespace {

// Argon2id 设计参数（报告 8.2.1：64MiB / 3 次 / 并行 1；盐 16B、输出 32B）
constexpr uint32_t kArgon2TCost   = 3;
constexpr uint32_t kArgon2MCostKiB = 65536;  // 64 MiB
constexpr uint32_t kArgon2Lanes   = 1;
constexpr uint32_t kSaltLen       = 16;
constexpr uint32_t kHashLen       = 32;
// bcrypt 备选参数（与 seed.sql 演示凭据一致：$2b$, cost 12）
constexpr unsigned long kBcryptCost = 12;

#ifdef INDBANK_HAVE_ARGON2
std::string argon2idHash(const std::string& plain)
{
    const std::string salt = bank::crypto::randomBytes(kSaltLen);
    const size_t encLen = argon2_encodedlen(kArgon2TCost, kArgon2MCostKiB,
                                            kArgon2Lanes, kSaltLen, kHashLen,
                                            Argon2_id);
    std::string encoded(encLen, '\0');
    const int rc = argon2id_hash_encoded(kArgon2TCost, kArgon2MCostKiB, kArgon2Lanes,
                                         plain.data(), plain.size(),
                                         salt.data(), salt.size(),
                                         kHashLen,
                                         encoded.data(), encLen);
    if (rc != ARGON2_OK) return "";
    encoded.resize(std::strlen(encoded.c_str()));
    return encoded;
}
#endif

#ifdef INDBANK_HAVE_CRYPT
std::string bcryptHash(const std::string& plain)
{
    char setting[64];
    if (crypt_gensalt_rn("$2b$", kBcryptCost, nullptr, 0,
                         setting, sizeof(setting)) == nullptr)
        return "";
    struct crypt_data data;
    std::memset(&data, 0, sizeof(data));
    const char* result = crypt_r(plain.c_str(), setting, &data);
    if (result == nullptr) return "";
    return std::string(result);
}

bool bcryptVerify(const std::string& plain, const std::string& encoded)
{
    struct crypt_data data;
    std::memset(&data, 0, sizeof(data));
    const char* result = crypt_r(plain.c_str(), encoded.c_str(), &data);
    if (result == nullptr) return false;
    // 常数时间比较，防时序侧信道（报告 8.2.1）
    return bank::crypto::constantTimeEquals(result, encoded);
}
#endif

}  // namespace

std::string hashAlgorithm()
{
#ifdef INDBANK_HAVE_ARGON2
    return "argon2id";
#elif defined(INDBANK_HAVE_CRYPT)
    return "bcrypt";
#else
    return "none";
#endif
}

std::string hashPassword(const std::string& plain)
{
#ifdef INDBANK_HAVE_ARGON2
    return argon2idHash(plain);
#elif defined(INDBANK_HAVE_CRYPT)
    return bcryptHash(plain);
#else
    (void)plain;
    return "";  // 构建缺哈希库：失败封闭，调用方返回通用错误
#endif
}

bool verifyPassword(const std::string& plain, const std::string& encoded)
{
    if (encoded.empty()) return false;
    if (encoded.rfind("$argon2", 0) == 0) {
#ifdef INDBANK_HAVE_ARGON2
        return argon2id_verify(encoded.c_str(), plain.data(), plain.size()) == ARGON2_OK;
#else
        return false;  // 未编译 argon2 支持却遇到 argon2 串：失败封闭
#endif
    }
    if (encoded.rfind("$2", 0) == 0) {  // $2a$ / $2b$ / $2y$
#ifdef INDBANK_HAVE_CRYPT
        return bcryptVerify(plain, encoded);
#else
        return false;
#endif
    }
    return false;  // 未知算法格式：绝不放行
}

bool needsRehash(const std::string& encoded)
{
#ifdef INDBANK_HAVE_ARGON2
    return encoded.rfind("$argon2id$", 0) != 0;
#else
    (void)encoded;
    return false;
#endif
}

}  // namespace bank::security