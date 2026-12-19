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

// 隐私条款当前版本（FR-PROF-05；历史版本见 privacy_consent）
inline constexpr const char* kPrivacyPolicyVersion = "v1.0";

struct SessionInfo {
    int64_t sessionId = 0;
    std::string sessionPublicId;
    int64_t userId = 0;
    std::string userPublicId;
    std::string username;
    std::string roleCode;    // USER / ADMIN
    std::string endpoint;    // USER / ADMIN
    bool mustChangePassword = false;  // 首登/重置后强制改密（AuthFilter 拦截）
};

// 登录（endpoint = "USER" / "ADMIN"）。所有写操作同一事务。
drogon::Task<drogon::HttpResponsePtr> login(const drogon::HttpRequestPtr& req,
                                            const std::string& endpoint);

// 异常登录环境模拟手机验证码校验（单变触发后换取会话 Cookie）。
drogon::Task<drogon::HttpResponsePtr> verifyLoginChallenge(const drogon::HttpRequestPtr& req,
                                                           const std::string& endpoint);

// 登出：撤销当前会话（数据归属：session 必须属于当前用户），清 Cookie。
drogon::Task<drogon::HttpResponsePtr> logout(const drogon::HttpRequestPtr& req);

// 校验令牌 → 会话信息；过期/撤销/空闲超时/账号停用/端别不符 → nullopt。
// 顺带节流刷新 last_active_at（>60s 才写，降低每请求写放大）。
drogon::Task<std::optional<SessionInfo>> validateSession(const std::string& token,
                                                         const std::string& endpoint);

// ---- B4 扩展 ----

// 注册（FR-AUTH-01）：唯一性/强度/GB11643/隐私确认；不自动开户；不自动登录
drogon::Task<drogon::HttpResponsePtr> registerUser(const drogon::HttpRequestPtr& req);

// 修改登录密码（FR-AUTH-05）：原密码+强度+两次一致+不同于旧；
// 成功后撤销该用户【全部】会话（表 8-7），要求重新登录
drogon::Task<drogon::HttpResponsePtr> changeLoginPassword(const drogon::HttpRequestPtr& req);

// 交易密码设置/修改（FR-AUTH-06）：6 位数字、≠登录密码；
// 首设验登录密码、修改验原交易密码；TRADE 凭据 5 次锁 30 分钟
drogon::Task<drogon::HttpResponsePtr> changeTradePassword(const drogon::HttpRequestPtr& req);

// 本人活跃会话列表（FR-PROF-04 / U-05）
drogon::Task<drogon::HttpResponsePtr> listSessions(const drogon::HttpRequestPtr& req);

// 撤销指定会话（归属校验；当前会话须走退出接口）
drogon::Task<drogon::HttpResponsePtr> revokeSession(const drogon::HttpRequestPtr& req,
                                                   const std::string& sessionPublicId);

// 交易密码校验（B6 资金接口复用，在调用方事务内执行）：
// 0=通过；40006=错误；40101=锁定；40401=未设置
drogon::Task<int> verifyTradePassword(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId,
    const std::string& tradePassword);

// 登录密码校验（敏感资料修改等复用，在调用方事务内执行）：
// 0=通过；1=错误；2=锁定；3=凭据缺失
drogon::Task<int> verifyLoginPassword(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId,
    const std::string& password,
    int threshold,
    int lockMinutes,
    int64_t& lockSecondsLeft);

// 客户端 IP（本地 Vite 代理场景取 X-Forwarded-For 首跳，否则 peer 地址）
std::string clientIp(const drogon::HttpRequestPtr& req);

// CSRF 防护（报告 8.7）：写方法校验 Origin 白名单（custom_config.allowed_origins）。
// 无 Origin 头的非浏览器客户端放行（SameSite=Lax 仍是第一道防线）。
bool originAllowed(const drogon::HttpRequestPtr& req);

}  // namespace bank::auth