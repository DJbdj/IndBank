#pragma once

// =====================================================================
// 认证与会话服务（B3 底座；B4 在此基础上扩展注册/改密/交易密码）
// 报告 8.1/8.2 落地：
//   - 令牌 256 位 CSPRNG（Base64URL），明文仅在 HttpOnly Cookie；
//     库内只存 SHA-256（user_session.token_hash）。
//   - 双端隔离（DF-27）：用户端 indbank_sid / 管理端 indbank_admin_sid，
//     会话 endpoint 与路径前缀必须一致；角色在服务端判定。
//   - 空闲 30 分钟 / 绝对 12 小时（system_config 参数驱动）。
//   - 失败锁定：先查 lock_until（锁定期不做哈希运算），失败计数达阈值
//     置锁定；成功清零。登录成功/失败均写 login_log + audit_log。
// =====================================================================

#include <drogon/drogon.h>

#include <cstdint>
#include <optional>
#include <string>

namespace bank::auth {

inline constexpr const char* kUserCookie  = "indbank_sid";
inline constexpr const char* kAdminCookie = "indbank_admin_sid";

struct SessionInfo {
    int64_t sessionId = 0;
    std::string sessionPublicId;
    int64_t userId = 0;
    std::string userPublicId;
    std::string username;
    std::string roleCode;    // USER / ADMIN
    std::string endpoint;    // USER / ADMIN
};

// 登录（endpoint = "USER" / "ADMIN"）。所有写操作同一事务。
drogon::Task<drogon::HttpResponsePtr> login(const drogon::HttpRequestPtr& req,
                                            const std::string& endpoint);

// 登出：撤销当前会话（数据归属：session 必须属于当前用户），清 Cookie。
drogon::Task<drogon::HttpResponsePtr> logout(const drogon::HttpRequestPtr& req);

// 校验令牌 → 会话信息；过期/撤销/空闲超时/账号停用/端别不符 → nullopt。
// 顺带节流刷新 last_active_at（>60s 才写，降低每请求写放大）。
drogon::Task<std::optional<SessionInfo>> validateSession(const std::string& token,
                                                         const std::string& endpoint);

// 客户端 IP（本地 Vite 代理场景取 X-Forwarded-For 首跳，否则 peer 地址）
std::string clientIp(const drogon::HttpRequestPtr& req);

// CSRF 防护（报告 8.7）：写方法校验 Origin 白名单（custom_config.allowed_origins）。
// 无 Origin 头的非浏览器客户端放行（SameSite=Lax 仍是第一道防线）。
bool originAllowed(const drogon::HttpRequestPtr& req);

}  // namespace bank::auth