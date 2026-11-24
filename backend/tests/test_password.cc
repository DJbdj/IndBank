// =====================================================================
// D12 密码哈希库独立测试（报告 8.2.1 验证计划第 1/3 项的落地证据）
// 不依赖 Drogon，在云构建节点直接编译运行：
//   g++ -std=c++20 -O2 -DINDBANK_HAVE_ARGON2=1 -DINDBANK_HAVE_CRYPT=1 \
//       -I backend backend/tests/test_password.cc \
//       backend/services/PasswordService.cc \
//       /usr/lib/x86_64-linux-gnu/libargon2.a \
//       /usr/lib/x86_64-linux-gnu/libcrypt.a \
//       -lcrypto -static-libstdc++ -static-libgcc -o test_password
// 用法：
//   ./test_password [seed_bcrypt_hash seed_password] [argon2_cli_encoded]
// 覆盖：bcrypt 公开已知向量 / seed 演示凭据 / argon2id 往返与耗时 /
//       argon2 CLI 交叉验证 / 畸形输入失败封闭。
// =====================================================================

#include "common/Crypto.h"
#include "services/PasswordService.h"

#include <chrono>
#include <cstdio>
#include <string>

static int failures = 0;

static void check(bool cond, const char* name)
{
    std::printf("[%s] %s\n", cond ? "PASS" : "FAIL", name);
    if (!cond) ++failures;
}

int main(int argc, char** argv)
{
    std::printf("hash backend: %s\n", bank::security::hashAlgorithm().c_str());

    // 1) bcrypt 公开已知向量（OpenBSD 测试向量，$2a$）
    check(bank::security::verifyPassword(
              "U*U", "$2a$05$CCCCCCCCCCCCCCCCCCCCC.E5YPO9kmyuRGyh0XouQYb4YMJKvyOeW"),
          "bcrypt known vector U*U");
    check(bank::security::verifyPassword(
              "U*U*", "$2a$05$CCCCCCCCCCCCCCCCCCCCC.VGOzA784oUp/Z0DY336zx7pLYAy0lwK"),
          "bcrypt known vector U*U*");
    check(!bank::security::verifyPassword(
              "wrong", "$2a$05$CCCCCCCCCCCCCCCCCCCCC.E5YPO9kmyuRGyh0XouQYb4YMJKvyOeW"),
          "bcrypt wrong password rejected");

    // 2) seed.sql 演示凭据（argv[1]=hash argv[2]=password）
    if (argc > 2) {
        check(bank::security::verifyPassword(argv[2], argv[1]),
              "seed credential verify");
        check(!bank::security::verifyPassword(std::string(argv[2]) + "x", argv[1]),
              "seed credential wrong password rejected");
    }

    // 3) argon2id 生成/往返/耗时（设计参数 m=64MiB t=3 p=1）
    const auto t0 = std::chrono::steady_clock::now();
    const std::string h = bank::security::hashPassword("Demo@12345");
    const auto t1 = std::chrono::steady_clock::now();
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count();
    check(!h.empty(), "hash generated");
    check(h.size() <= 255, "hash fits VARCHAR(255)");
    check(h.rfind("$argon2id$", 0) == 0, "new hash is argon2id");
    check(bank::security::verifyPassword("Demo@12345", h), "argon2id roundtrip");
    check(!bank::security::verifyPassword("Demo@12345x", h), "argon2id wrong password rejected");
    check(bank::security::needsRehash("$2b$12$CCCCCCCCCCCCCCCCCCCCC.E5YPO9kmyuRGyh0XouQYb4YMJKvyOeW"),
          "bcrypt flagged for rehash");
    check(!bank::security::needsRehash(h), "argon2id not flagged for rehash");
    std::printf("argon2id hash time: %lld ms (m=64MiB,t=3,p=1)\n",
                static_cast<long long>(ms));

    // 4) argon2 CLI 交叉验证（argv[3]，独立实现产生的编码串）
    if (argc > 3)
        check(bank::security::verifyPassword("Demo@12345", argv[3]),
              "argon2 CLI cross-verify");

    // 5) 畸形输入失败封闭
    check(!bank::security::verifyPassword("x", ""), "empty hash rejected");
    check(!bank::security::verifyPassword("x", "plaintext"), "unknown format rejected");
    check(!bank::security::verifyPassword("x", "$argon2id$garbage"), "malformed argon2 rejected");

    // 6) 令牌/UUID 基础设施顺带自检
    const std::string token = bank::crypto::randomTokenBase64Url(32);
    check(token.size() == 43, "256-bit token base64url length 43");
    check(bank::crypto::sha256Hex("abc") ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 known vector abc");
    check(bank::crypto::uuidV4().size() == 36, "uuid length 36");

    if (failures) {
        std::printf("RESULT: %d FAILURES\n", failures);
        return 1;
    }
    std::printf("RESULT: ALL PASS\n");
    return 0;
}