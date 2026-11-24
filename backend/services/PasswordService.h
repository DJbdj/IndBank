#pragma once

// =====================================================================
// 密码哈希服务（D12：Argon2id 首选，bcrypt 备选；报告 8.2.1）
//   - 新哈希一律 Argon2id（参数：m=64MiB, t=3, p=1, salt=16B, hash=32B，
//     设计值，云端实测耗时后如需校准须同步报告第 8/12 章）。
//   - 校验兼容 seed.sql 的 bcrypt($2b$, cost 12) 编码串；
//     needsRehash() 供 B4 登录成功后透明升级。
//   - 编译期开关由 sync-backend.ps1 PORTABLE 块注入：
//     INDBANK_HAVE_ARGON2（静态 libargon2.a）/ INDBANK_HAVE_CRYPT（静态 libcrypt.a）。
//   - 本服务不依赖 Drogon，可在构建节点独立单元测试（标准向量）。
//   - 失败封闭：任何库错误都按「校验不通过」处理，绝不放行。
// =====================================================================

#include <string>

namespace bank::security {

// 当前用于【生成】新哈希的算法名（"argon2id" / "bcrypt" / "none"）
std::string hashAlgorithm();

// 生成编码串（含算法/参数/盐，≤255 字符，落 security_credential.credential_hash）。
// 失败返回空串，调用方记日志并返回通用错误。
std::string hashPassword(const std::string& plain);

// 校验：自动识别 $argon2id$ / $2b$ 等编码串前缀。常数时间比较。
bool verifyPassword(const std::string& plain, const std::string& encoded);

// 是否建议升级（bcrypt → argon2id）；B4 登录成功路径调用
bool needsRehash(const std::string& encoded);

}  // namespace bank::security