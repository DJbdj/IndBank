#pragma once

// =====================================================================
// 身份证加密存储与盲索引（D2，报告 8.3）
//   AES-256-GCM：每条独立随机 12B IV；密文布局 IV(12) ‖ ciphertext ‖ tag(16)
//   盲索引：HMAC-SHA256(独立密钥, 规范化证件号)  hex64
//   密钥经环境变量 INDBANK_IDCARD_KEY / INDBANK_BIDX_KEY 注入（64 hex = 32B），
//   不写入配置文件与版本库；**缺失或长度不合规拒绝启动**（main.cc 校验）。
//   明文仅在注册/审核内存中短暂存在；响应与日志只出现脱敏值。
// =====================================================================

#include <string>

namespace bank::field {

// 启动校验：两个环境变量存在且为 64 位 hex
bool keysAvailable();

// 加密 → 二进制串（落 VARBINARY(512)）；失败返回空串
std::string encryptIdCard(const std::string& plain);

// 解密；格式/认证失败返回空串（seed 占位密文即走此分支，调用方展示占位说明）
std::string decryptIdCard(const std::string& cipher);

// 规范化 + HMAC 盲索引（hex64）；密钥缺失返回空串
std::string blindIndex(const std::string& idCard);

}  // namespace bank::field