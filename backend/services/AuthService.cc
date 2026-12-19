#include "services/AuthService.h"

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/IdentityRules.h"
#include "common/Mask.h"
#include "common/RateLimiter.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/ConfigService.h"
#include "services/FieldCrypto.h"
#include "services/PasswordService.h"

#include <cstdlib>
#include <memory>

namespace bank::auth {

using drogon::HttpResponsePtr;
using drogon::orm::Transaction;

namespace {

std::string cookieNameFor(const std::string& endpoint)
{
    return endpoint == "ADMIN" ? kAdminCookie : kUserCookie;
}

drogon::Task<> insertLoginLog(const std::shared_ptr<Transaction>& tr,
                              int64_t userId,  // 0 → NULL（用户名不存在）
                              const std::string& attempt,
                              const std::string& endpoint,
                              const std::string& ip,
                              const std::string& userAgent,
                              const std::string& result,
                              const std::string& failReason)
{
    co_await tr->execSqlCoro(
        "INSERT INTO login_log "
        "(user_id, username_attempt, login_type, ip_address, device_info, result, fail_reason) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)",
        userId == 0 ? std::optional<int64_t>{} : std::optional<int64_t>{userId},
        attempt, endpoint, ip,
        userAgent.empty() ? std::optional<std::string>{} : std::optional<std::string>{userAgent},
        result,
        failReason.empty() ? std::optional<std::string>{} : std::optional<std::string>{failReason});
}

// 失败统一出口：login_log + audit 与失败计数同事务提交后返回错误。
// tr 按值接收：commit 需要独占所有权。
drogon::Task<HttpResponsePtr> loginFailure(std::shared_ptr<Transaction> tr,
                                           int64_t userId,
                                           const std::string& attempt,
                                           const std::string& endpoint,
                                           const std::string& ip,
                                           const std::string& userAgent,
                                           const std::string& reason,
                                           int code,
                                           const std::string& message,
                                           const std::string& requestId)
{
    co_await insertLoginLog(tr, userId, attempt, endpoint, ip, userAgent, "FAILED", reason);
    audit::Entry e;
    e.operatorId   = userId;
    e.operatorRole = endpoint;
    e.actionType   = "LOGIN";
    e.objectType   = "USER";
    e.objectId     = attempt;
    e.afterValue   = reason;
    e.requestId    = requestId;
    e.ipAddress    = ip;
    e.result       = "FAILED";
    co_await audit::write(tr, e);
    const bool committed = co_await db::commit(std::move(tr));
    co_return committed ? failAuto(code, message)
                        : failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
}

// 凭据校验 + 失败计数/锁定（LOGIN 与 TRADE 共用；锁定期不做哈希运算）
enum class CredCheck { Ok, Wrong, Locked, Missing };

drogon::Task<CredCheck> checkCredential(
    const std::shared_ptr<Transaction>& tr,
    int64_t userId,
    const std::string& type,
    const std::string& plain,
    int threshold,
    int lockMinutes,
    int64_t& lockSecondsLeft)
{
    lockSecondsLeft = 0;
    auto r = co_await tr->execSqlCoro(
        "SELECT credential_id, credential_hash, fail_count, "
        "       TIMESTAMPDIFF(SECOND, NOW(3), lock_until) AS lock_left "
        "FROM security_credential WHERE user_id = ? AND credential_type = ? FOR UPDATE",
        userId, type);
    if (r.empty()) co_return CredCheck::Missing;
    const auto row = r[0];
    lockSecondsLeft = row["lock_left"].isNull() ? 0 : row["lock_left"].as<int64_t>();
    if (lockSecondsLeft > 0) co_return CredCheck::Locked;
    if (!security::verifyPassword(plain, row["credential_hash"].as<std::string>())) {
        const int fails = row["fail_count"].as<int>() + 1;
        if (fails >= threshold)
            co_await tr->execSqlCoro(
                "UPDATE security_credential SET fail_count = ?, "
                "lock_until = DATE_ADD(NOW(3), INTERVAL ? MINUTE) WHERE credential_id = ?",
                fails, lockMinutes, row["credential_id"].as<int64_t>());
        else
            co_await tr->execSqlCoro(
                "UPDATE security_credential SET fail_count = ? WHERE credential_id = ?",
                fails, row["credential_id"].as<int64_t>());
        co_return CredCheck::Wrong;
    }
    co_await tr->execSqlCoro(
        "UPDATE security_credential SET fail_count = 0, lock_until = NULL WHERE credential_id = ?",
        row["credential_id"].as<int64_t>());
    co_return CredCheck::Ok;
}

// trade_pwd_lock 参数形如 "5/30"（次数/分钟）
drogon::Task<std::pair<int, int>> tradeLockParams()
{
    const std::string raw = co_await ConfigService::instance().getString("trade_pwd_lock", "5/30");
    const auto slash = raw.find('/');
    int n = 5, m = 30;
    if (slash != std::string::npos) {
        n = std::atoi(raw.substr(0, slash).c_str());
        m = std::atoi(raw.substr(slash + 1).c_str());
    }
    co_return std::make_pair(n > 0 ? n : 5, m > 0 ? m : 30);
}

drogon::Cookie makeSessionCookie(const std::string& endpoint,
                                 const std::string& token,
                                 int maxAgeSeconds)
{
    drogon::Cookie c(cookieNameFor(endpoint), token);
    c.setHttpOnly(true);
    c.setSameSite(drogon::Cookie::SameSite::kLax);
    c.setPath("/");
    c.setMaxAge(maxAgeSeconds);
    // 生产环境置 custom_config.cookie_secure=true 追加 Secure（报告 8.2.3）
    const auto& custom = drogon::app().getCustomConfig();
    if (custom.get("cookie_secure", false).asBool())
        c.setSecure(true);
    return c;
}

// UA 粗粒度归一化：提取 OS 家族 + 浏览器主类型，避免浏览器小版本自动升级误触发异常。
// 非标准浏览器（如 curl / 脚本测试 UA）按首段标识归一化，保证不同客户端可区分。
std::string normalizeUserAgent(std::string_view ua)
{
    auto trim = [](std::string_view s) {
        size_t b = 0, e = s.size();
        while (b < e && static_cast<unsigned char>(s[b]) <= ' ') ++b;
        while (e > b && static_cast<unsigned char>(s[e - 1]) <= ' ') --e;
        return s.substr(b, e - b);
    };
    ua = trim(ua);
    if (ua.empty()) return "Other|Empty";

    auto has = [&](std::string_view needle) {
        return ua.find(needle) != std::string_view::npos;
    };

    std::string os = "Other";
    if (has("Windows")) os = "Windows";
    else if (has("iPhone") || has("iPad") || has("iOS")) os = "iOS";
    else if (has("Android")) os = "Android";
    else if (has("Macintosh") || has("Mac OS X")) os = "macOS";
    else if (has("Linux")) os = "Linux";

    std::string browser;
    if (has("Edg/") || has("Edge/")) browser = "Edge";
    else if (has("OPR/") || has("Opera")) browser = "Opera";
    else if (has("Firefox/")) browser = "Firefox";
    else if (has("Chrome/") || has("CriOS/")) browser = "Chrome";
    else if (has("Safari/")) browser = "Safari";

    if (!browser.empty()) return os + "|" + browser;

    const size_t slash = ua.find('/');
    std::string_view token = (slash == std::string_view::npos) ? ua : ua.substr(0, slash);
    if (token.size() > 48) token = token.substr(0, 48);
    return os + "|" + std::string(token);
}

// 公共会话签发与提交逻辑（普通登录与模拟手机验证码二次核验共用）
drogon::Task<HttpResponsePtr> issueSessionAndResponse(
    std::shared_ptr<Transaction> tr,
    const drogon::orm::Row& u,
    const std::string& usernameAttempt,
    const std::string& endpoint,
    const std::string& ip,
    const std::string& ua,
    const std::string& requestId,
    int idleMin,
    int absHours,
    const std::string& loginNote)
{
    const int64_t userId = u["user_id"].as<int64_t>();

    // ---- 并发会话上限 3（FR-AUTH-08）：超限踢最旧活跃会话 ----
    for (;;) {
        auto cnt = co_await tr->execSqlCoro(
            "SELECT COUNT(*) AS n FROM user_session "
            "WHERE user_id = ? AND endpoint = ? AND revoked_at IS NULL AND expires_at > NOW(3)",
            userId, endpoint);
        if (cnt[0]["n"].as<int64_t>() < 3) break;
        co_await tr->execSqlCoro(
            "UPDATE user_session SET revoked_at = NOW(3) "
            "WHERE user_id = ? AND endpoint = ? AND revoked_at IS NULL AND expires_at > NOW(3) "
            "ORDER BY last_active_at ASC LIMIT 1",
            userId, endpoint);
    }

    // ---- 创建会话 ----
    const std::string token = crypto::randomTokenBase64Url(32);
    const std::string tokenHash = crypto::sha256Hex(token);
    const std::string sessionPublicId = crypto::uuidV4();
    co_await tr->execSqlCoro(
        "INSERT INTO user_session "
        "(public_id, user_id, endpoint, token_hash, ip_address, user_agent, "
        " last_active_at, expires_at) "
        "VALUES (?, ?, ?, ?, ?, ?, NOW(3), DATE_ADD(NOW(3), INTERVAL ? HOUR))",
        sessionPublicId, userId, endpoint, tokenHash, ip,
        ua.empty() ? std::optional<std::string>{} : std::optional<std::string>{ua},
        absHours);
    co_await tr->execSqlCoro(
        "UPDATE `user` SET last_login_at = NOW(3) WHERE user_id = ?", userId);
    co_await insertLoginLog(tr, userId, usernameAttempt, endpoint, ip, ua, "SUCCESS", loginNote);

    audit::Entry e;
    e.operatorId   = userId;
    e.operatorRole = endpoint;
    e.actionType   = "LOGIN";
    e.objectType   = "SESSION";
    e.objectId     = sessionPublicId;
    e.afterValue   = loginNote;
    e.requestId    = requestId;
    e.ipAddress    = ip;
    e.result       = "SUCCESS";
    co_await audit::write(tr, e);

    const bool committed = co_await db::commit(std::move(tr));
    if (!committed)
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");

    Json::Value user;
    user["public_id"]            = u["public_id"].as<std::string>();
    user["username"]             = u["username"].as<std::string>();
    user["real_name"]            = mask::name(u["real_name"].as<std::string>());
    user["phone"]                = mask::phone(u["phone"].as<std::string>());
    user["must_change_password"] = u["must_change_password"].as<bool>();
    user["role"]                 = endpoint;
    Json::Value session;
    session["public_id"]      = sessionPublicId;
    session["endpoint"]       = endpoint;
    session["expires_in"]     = absHours * 3600;
    session["idle_timeout"]   = idleMin * 60;
    Json::Value data;
    data["user"]    = user;
    data["session"] = session;

    auto resp = ok(data);
    resp->addCookie(makeSessionCookie(endpoint, token, absHours * 3600));
    co_return resp;
}

}  // namespace

std::string clientIp(const drogon::HttpRequestPtr& req)
{
    // 部署形态：浏览器 → 本机 Vite 代理 → Drogon，XFF 由可信本地代理附加
    const std::string xff = req->getHeader("x-forwarded-for");
    if (!xff.empty()) {
        const auto comma = xff.find(',');
        std::string first = comma == std::string::npos ? xff : xff.substr(0, comma);
        while (!first.empty() && first.front() == ' ') first.erase(first.begin());
        if (!first.empty()) return first;
    }
    return req->peerAddr().toIp();
}

bool originAllowed(const drogon::HttpRequestPtr& req)
{
    const std::string origin = req->getHeader("origin");
    if (origin.empty()) return true;  // 非浏览器客户端；SameSite=Lax 兜底
    const auto& custom = drogon::app().getCustomConfig();
    const auto& allowed = custom["allowed_origins"];
    if (allowed.isArray()) {
        for (const auto& a : allowed)
            if (a.isString() && a.asString() == origin) return true;
    }
    return false;
}

drogon::Task<HttpResponsePtr> login(const drogon::HttpRequestPtr& req,
                                    const std::string& endpoint)
{
    // ---- 参数与 CSRF（事务外）----
    std::string username, password;
    try {
        if (!originAllowed(req))
            co_return failAuto(err::kForbidden, "不允许的跨域请求");
        const auto& body = validate::jsonObject(req);
        username = validate::requireString(body, "username", 4, 32, "用户名");
        password = validate::requireString(body, "password", 6, 64, "密码");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }

    // 用户名维度限流（与 RateLimitFilter 的 IP+接口维度叠加，报告 8.1.4）
    {
        const auto& rl = drogon::app().getCustomConfig()["rate_limit"];
        if (!RateLimiter::instance().allow(username + "|login",
                                           rl.get("login_max", 10).asInt(),
                                           rl.get("window_seconds", 60).asInt()))
            co_return failAuto(err::kTooManyRequests, "操作过于频繁，请稍后再试");
    }

    const std::string ip = clientIp(req);
    std::string ua = req->getHeader("user-agent");
    if (ua.size() > 255) ua.resize(255);
    const std::string requestId = crypto::uuidV4();

    const int idleMin      = co_await ConfigService::instance().getInt("session_idle_timeout", 30);
    const int absHours     = co_await ConfigService::instance().getInt("session_absolute_ttl", 12);
    const int failThreshold = co_await ConfigService::instance().getInt("login_fail_threshold", 5);
    const int lockMin      = co_await ConfigService::instance().getInt("login_lock_duration", 15);

    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();

        // ---- 用户（用户名或手机号，DI-03）----
        auto ur = co_await tr->execSqlCoro(
            "SELECT user_id, public_id, username, real_name, phone, status, must_change_password "
            "FROM `user` WHERE username = ? OR phone = ?",
            username, username);
        if (ur.empty()) {
            co_return co_await loginFailure(std::move(tr), 0, username, endpoint, ip, ua,
                                            "USER_NOT_FOUND", err::kUnauthorized,
                                            "用户名或密码错误", requestId);
        }
        const auto u = ur[0];
        const int64_t userId = u["user_id"].as<int64_t>();

        // ---- 凭据（FOR UPDATE：失败计数并发安全）----
        auto cr = co_await tr->execSqlCoro(
            "SELECT credential_id, credential_hash, fail_count, "
            "       TIMESTAMPDIFF(SECOND, NOW(3), lock_until) AS lock_seconds_left "
            "FROM security_credential "
            "WHERE user_id = ? AND credential_type = 'LOGIN' FOR UPDATE",
            userId);
        if (cr.empty()) {
            co_return co_await loginFailure(std::move(tr), userId, username, endpoint, ip, ua,
                                            "NO_CREDENTIAL", err::kUnauthorized,
                                            "用户名或密码错误", requestId);
        }
        const auto cred = cr[0];

        // ---- 锁定期直接拒绝：不执行哈希运算（报告 8.2.2，防侧信道/资源消耗）----
        const int64_t lockLeft = cred["lock_seconds_left"].isNull()
                                     ? 0 : cred["lock_seconds_left"].as<int64_t>();
        if (lockLeft > 0) {
            const int64_t mins = (lockLeft + 59) / 60;
            co_return co_await loginFailure(
                std::move(tr), userId, username, endpoint, ip, ua, "LOCKED",
                err::kUnauthorized,
                "密码错误次数过多，账号已锁定，请 " + std::to_string(mins) + " 分钟后重试",
                requestId);
        }

        // ---- 校验哈希 ----
        const std::string storedHash = cred["credential_hash"].as<std::string>();
        if (!security::verifyPassword(password, storedHash)) {
            const int fails = cred["fail_count"].as<int>() + 1;
            if (fails >= failThreshold) {
                co_await tr->execSqlCoro(
                    "UPDATE security_credential "
                    "SET fail_count = ?, lock_until = DATE_ADD(NOW(3), INTERVAL ? MINUTE) "
                    "WHERE credential_id = ?",
                    fails, lockMin, cred["credential_id"].as<int64_t>());
                co_return co_await loginFailure(
                    std::move(tr), userId, username, endpoint, ip, ua, "LOCKED_NOW",
                    err::kUnauthorized,
                    "密码错误次数过多，账号已锁定 " + std::to_string(lockMin) + " 分钟",
                    requestId);
            }
            co_await tr->execSqlCoro(
                "UPDATE security_credential SET fail_count = ? WHERE credential_id = ?",
                fails, cred["credential_id"].as<int64_t>());
            co_return co_await loginFailure(std::move(tr), userId, username, endpoint, ip, ua,
                                            "BAD_PASSWORD", err::kUnauthorized,
                                            "用户名或密码错误", requestId);
        }
        co_await tr->execSqlCoro(
            "UPDATE security_credential SET fail_count = 0, lock_until = NULL "
            "WHERE credential_id = ?",
            cred["credential_id"].as<int64_t>());

        // ---- bcrypt → Argon2id 透明升级（D12，登录成功路径）----
        if (security::needsRehash(storedHash)) {
            const std::string upgraded = security::hashPassword(password);
            if (!upgraded.empty())
                co_await tr->execSqlCoro(
                    "UPDATE security_credential SET credential_hash = ? WHERE credential_id = ?",
                    upgraded, cred["credential_id"].as<int64_t>());
        }

        // ---- 账号状态（密码正确后才暴露，防枚举）----
        const std::string userStatus = u["status"].as<std::string>();
        if (userStatus != "ACTIVE") {
            const std::string reason = (userStatus == "LOCKED") ? "FROZEN" : "DISABLED";
            const std::string msg = (userStatus == "LOCKED")
                                        ? "账号因登录环境异常已被冻结，请联系管理员解冻"
                                        : "账号已停用，请联系管理员";
            co_return co_await loginFailure(std::move(tr), userId, username, endpoint, ip, ua,
                                            reason, err::kForbidden, msg, requestId);
        }

        // ---- 角色与端别隔离（DF-27；密码正确后才暴露）----
        auto rr = co_await tr->execSqlCoro(
            "SELECT r.role_code FROM user_role ur "
            "JOIN role r ON r.role_id = ur.role_id "
            "WHERE ur.user_id = ? AND r.role_code = ? AND r.status = 'ACTIVE'",
            userId, endpoint);
        if (rr.empty()) {
            co_return co_await loginFailure(
                std::move(tr), userId, username, endpoint, ip, ua, "ENDPOINT_FORBIDDEN",
                err::kForbidden,
                endpoint == "ADMIN" ? "该账号无管理端登录权限" : "该账号不能从用户端入口登录",
                requestId);
        }

        // ---- CP13 登录环境异常检测（新 IP / 新 UA 单变模拟短信校验，双变自动冻结）----
        const int envGuardEnabled = co_await ConfigService::instance().getInt("login_env_guard_enabled", 1);
        if (envGuardEnabled != 0) {
            const std::string userPublicId = u["public_id"].as<std::string>();
            auto uf = co_await tr->execSqlCoro(
                "SELECT MAX(created_at) AS unfreeze_at FROM audit_log "
                "WHERE object_type = 'USER' AND object_id = ? "
                "  AND before_value = 'LOCKED' AND after_value = 'ACTIVE' AND result = 'SUCCESS'",
                userPublicId);
            const bool hasUnfreeze = !uf.empty() && !uf[0]["unfreeze_at"].isNull();

            auto base = hasUnfreeze
                ? co_await tr->execSqlCoro(
                      "SELECT ip_address, COALESCE(device_info, '') AS device_info "
                      "FROM login_log "
                      "WHERE user_id = ? AND login_type = ? AND result = 'SUCCESS' "
                      "  AND created_at > ? "
                      "ORDER BY created_at DESC LIMIT 1",
                      userId, endpoint, uf[0]["unfreeze_at"].as<std::string>())
                : co_await tr->execSqlCoro(
                      "SELECT ip_address, COALESCE(device_info, '') AS device_info "
                      "FROM login_log "
                      "WHERE user_id = ? AND login_type = ? AND result = 'SUCCESS' "
                      "ORDER BY created_at DESC LIMIT 1",
                      userId, endpoint);

            if (!base.empty()) {
                const std::string baseIp = base[0]["ip_address"].as<std::string>();
                const std::string baseUa = base[0]["device_info"].as<std::string>();
                const std::string curUaFp = normalizeUserAgent(ua);
                const std::string baseUaFp = normalizeUserAgent(baseUa);
                const bool ipChanged = (ip != baseIp);
                const bool uaChanged = (curUaFp != baseUaFp);

                if (ipChanged && uaChanged) {
                    const int adminAutoFreeze =
                        co_await ConfigService::instance().getInt("admin_env_auto_freeze", 0);
                    if (endpoint == "USER" || adminAutoFreeze != 0) {
                        co_await tr->execSqlCoro(
                            "UPDATE `user` SET status = 'LOCKED' WHERE user_id = ?", userId);
                        co_await tr->execSqlCoro(
                            "UPDATE user_session SET revoked_at = NOW(3) "
                            "WHERE user_id = ? AND revoked_at IS NULL",
                            userId);
                        co_await insertLoginLog(tr, userId, username, endpoint, ip, ua,
                                                "FAILED", "ENV_ANOMALY_FROZEN");
                        audit::Entry fe;
                        fe.operatorId   = userId;
                        fe.operatorRole = endpoint;
                        fe.actionType   = "ACCOUNT_FROZEN";
                        fe.objectType   = "USER";
                        fe.objectId     = userPublicId;
                        fe.beforeValue  = "ACTIVE";
                        fe.afterValue   = "LOCKED";
                        fe.requestId    = requestId;
                        fe.ipAddress    = ip;
                        fe.result       = "SUCCESS";
                        co_await audit::write(tr, fe);

                        const bool committed = co_await db::commit(std::move(tr));
                        co_return committed
                            ? failAuto(err::kForbidden,
                                       "检测到登录 IP 与设备环境同时变更，账号已自动冻结，请联系管理员解冻")
                            : failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
                    }
                }

                if (ipChanged || uaChanged) {
                    const std::string reason = (ipChanged && uaChanged)
                                                   ? "NEW_IP_AND_UA"
                                                   : (ipChanged ? "NEW_IP" : "NEW_UA");
                    const int smsTtl =
                        co_await ConfigService::instance().getInt("login_sms_ttl_seconds", 300);
                    const std::string smsCode = crypto::randomDigits(6);
                    const std::string codeHash = crypto::sha256Hex(smsCode);
                    const std::string challengePublicId = crypto::uuidV4();

                    // 使该端别旧的未消费挑战失效
                    co_await tr->execSqlCoro(
                        "UPDATE login_challenge SET used_at = NOW(3) "
                        "WHERE user_id = ? AND endpoint = ? AND used_at IS NULL",
                        userId, endpoint);
                    co_await tr->execSqlCoro(
                        "INSERT INTO login_challenge "
                        "(public_id, user_id, endpoint, reason, ip_address, device_info, "
                        " ua_fingerprint, code_hash, expires_at) "
                        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, DATE_ADD(NOW(3), INTERVAL ? SECOND))",
                        challengePublicId, userId, endpoint, reason, ip, ua, curUaFp, codeHash, smsTtl);
                    co_await insertLoginLog(tr, userId, username, endpoint, ip, ua,
                                            "FAILED", "CHALLENGE_REQUIRED:" + reason);
                    audit::Entry ce;
                    ce.operatorId   = userId;
                    ce.operatorRole = endpoint;
                    ce.actionType   = "LOGIN_CHALLENGE";
                    ce.objectType   = "USER";
                    ce.objectId     = userPublicId;
                    ce.afterValue   = reason;
                    ce.requestId    = requestId;
                    ce.ipAddress    = ip;
                    ce.result       = "SUCCESS";
                    co_await audit::write(tr, ce);

                    const bool committed = co_await db::commit(std::move(tr));
                    if (!committed)
                        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");

                    const std::string maskedPhone = mask::phone(u["phone"].as<std::string>());
                    LOG_INFO << "[SIMULATED_SMS] user=" << u["username"].as<std::string>()
                             << " phone=" << maskedPhone
                             << " reason=" << reason
                             << " code=" << smsCode
                             << " ttl=" << smsTtl << "s";

                    Json::Value data;
                    data["challenge_required"] = true;
                    data["challenge_id"]       = challengePublicId;
                    data["reason"]             = reason;
                    data["masked_phone"]       = maskedPhone;
                    data["expires_in"]         = smsTtl;
                    data["mock_sms_code"]      = smsCode;
                    co_return ok(data);
                }
            }
        }

        co_return co_await issueSessionAndResponse(
            std::move(tr), u, username, endpoint, ip, ua, requestId, idleMin, absHours, "");
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "login db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
    catch (const std::exception& e) {
        LOG_ERROR << "login error: " << e.what();
        co_return failAuto(err::kInternalError, "服务器内部错误");
    }
}

drogon::Task<HttpResponsePtr> verifyLoginChallenge(const drogon::HttpRequestPtr& req,
                                                   const std::string& endpoint)
{
    std::string challengeId, smsCode;
    try {
        if (!originAllowed(req))
            co_return failAuto(err::kForbidden, "不允许的跨域请求");
        const auto& body = validate::jsonObject(req);
        challengeId = validate::requireString(body, "challenge_id", 36, 36, "校验标识");
        smsCode     = validate::requireString(body, "sms_code", 6, 6, "手机验证码");
        for (char c : smsCode) {
            if (c < '0' || c > '9')
                throw validate::ValidationError("手机验证码须为 6 位数字");
        }
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }

    {
        const auto& rl = drogon::app().getCustomConfig()["rate_limit"];
        if (!RateLimiter::instance().allow(challengeId + "|login_verify",
                                           rl.get("login_max", 10).asInt(),
                                           rl.get("window_seconds", 60).asInt()))
            co_return failAuto(err::kTooManyRequests, "操作过于频繁，请稍后再试");
    }

    const std::string ip = clientIp(req);
    std::string ua = req->getHeader("user-agent");
    if (ua.size() > 255) ua.resize(255);
    const std::string curUaFp = normalizeUserAgent(ua);
    const std::string requestId = crypto::uuidV4();

    const int idleMin  = co_await ConfigService::instance().getInt("session_idle_timeout", 30);
    const int absHours = co_await ConfigService::instance().getInt("session_absolute_ttl", 12);
    const int maxFails = co_await ConfigService::instance().getInt("login_sms_max_fails", 3);

    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto cr = co_await tr->execSqlCoro(
            "SELECT challenge_id, user_id, endpoint, reason, ip_address, ua_fingerprint, "
            "       code_hash, fail_count, "
            "       (used_at IS NOT NULL) AS is_used, "
            "       (expires_at <= NOW(3)) AS is_expired "
            "FROM login_challenge WHERE public_id = ? FOR UPDATE",
            challengeId);
        if (cr.empty()) {
            co_return failAuto(err::kUnauthorized, "验证会话无效或已过期，请重新登录");
        }
        const auto c = cr[0];
        const int64_t challengeDbId = c["challenge_id"].as<int64_t>();
        const int64_t userId        = c["user_id"].as<int64_t>();

        if (c["endpoint"].as<std::string>() != endpoint ||
            c["is_used"].as<int>() != 0 ||
            c["is_expired"].as<int>() != 0) {
            co_return failAuto(err::kUnauthorized, "验证码已失效或过期，请重新登录");
        }
        if (c["ip_address"].as<std::string>() != ip ||
            c["ua_fingerprint"].as<std::string>() != curUaFp) {
            co_return failAuto(err::kForbidden, "当前环境与发起验证时不一致，请重新登录");
        }

        auto ur = co_await tr->execSqlCoro(
            "SELECT user_id, public_id, username, real_name, phone, status, must_change_password "
            "FROM `user` WHERE user_id = ? FOR UPDATE",
            userId);
        if (ur.empty())
            co_return failAuto(err::kUnauthorized, "用户不存在");
        const auto u = ur[0];
        const std::string username = u["username"].as<std::string>();
        const std::string userStatus = u["status"].as<std::string>();
        if (userStatus != "ACTIVE") {
            const std::string msg = (userStatus == "LOCKED")
                                        ? "账号因登录环境异常已被冻结，请联系管理员解冻"
                                        : "账号已停用，请联系管理员";
            co_return failAuto(err::kForbidden, msg);
        }

        auto rr = co_await tr->execSqlCoro(
            "SELECT r.role_code FROM user_role ur "
            "JOIN role r ON r.role_id = ur.role_id "
            "WHERE ur.user_id = ? AND r.role_code = ? AND r.status = 'ACTIVE'",
            userId, endpoint);
        if (rr.empty())
            co_return failAuto(err::kForbidden, "无权访问该登录入口");

        const std::string inputHash = crypto::sha256Hex(smsCode);
        const std::string storedHash = c["code_hash"].as<std::string>();
        if (!crypto::constantTimeEquals(inputHash, storedHash)) {
            const int fails = c["fail_count"].as<int>() + 1;
            if (fails >= maxFails) {
                co_await tr->execSqlCoro(
                    "UPDATE login_challenge SET fail_count = ?, used_at = NOW(3) "
                    "WHERE challenge_id = ?",
                    fails, challengeDbId);
                co_return co_await loginFailure(
                    std::move(tr), userId, username, endpoint, ip, ua,
                    "SMS_CODE_MAX_FAILS", err::kUnauthorized,
                    "验证码错误次数过多，请重新登录获取新验证码", requestId);
            }
            co_await tr->execSqlCoro(
                "UPDATE login_challenge SET fail_count = ? WHERE challenge_id = ?",
                fails, challengeDbId);
            co_return co_await loginFailure(
                std::move(tr), userId, username, endpoint, ip, ua,
                "BAD_SMS_CODE", err::kUnauthorized,
                "手机验证码错误，请重试（剩余 " + std::to_string(maxFails - fails) + " 次机会）",
                requestId);
        }

        co_await tr->execSqlCoro(
            "UPDATE login_challenge SET used_at = NOW(3) WHERE challenge_id = ?",
            challengeDbId);

        co_return co_await issueSessionAndResponse(
            std::move(tr), u, username, endpoint, ip, ua, requestId,
            idleMin, absHours, "CHALLENGE_VERIFIED:" + c["reason"].as<std::string>());
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "verifyLoginChallenge db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
    catch (const std::exception& e) {
        LOG_ERROR << "verifyLoginChallenge error: " << e.what();
        co_return failAuto(err::kInternalError, "服务器内部错误");
    }
}

drogon::Task<std::optional<SessionInfo>> validateSession(const std::string& token,
                                                         const std::string& endpoint)
{
    if (token.empty()) co_return std::nullopt;
    const int idleMin = co_await ConfigService::instance().getInt("session_idle_timeout", 30);
    const std::string tokenHash = crypto::sha256Hex(token);

    auto r = co_await db::bankDb()->execSqlCoro(
        "SELECT s.session_id, s.public_id AS session_public_id, s.user_id, s.endpoint, "
        "       u.public_id AS user_public_id, u.username, u.must_change_password "
        "FROM user_session s JOIN `user` u ON u.user_id = s.user_id "
        "WHERE s.token_hash = ? AND s.revoked_at IS NULL "
        "  AND s.expires_at > NOW(3) "
        "  AND s.last_active_at > DATE_SUB(NOW(3), INTERVAL ? MINUTE) "
        "  AND u.status = 'ACTIVE'",
        tokenHash, idleMin);
    if (r.empty()) co_return std::nullopt;
    const auto row = r[0];
    if (row["endpoint"].as<std::string>() != endpoint)
        co_return std::nullopt;  // 双端 Cookie/会话隔离（DF-27）

    // 角色必须与会话端别一致（服务端判定，不信任前端）
    auto rr = co_await db::bankDb()->execSqlCoro(
        "SELECT r.role_code FROM user_role ur "
        "JOIN role r ON r.role_id = ur.role_id "
        "WHERE ur.user_id = ? AND r.role_code = ? AND r.status = 'ACTIVE'",
        row["user_id"].as<int64_t>(), endpoint);
    if (rr.empty()) co_return std::nullopt;

    // 节流刷新活跃时间（单语句原子写；>60s 才落库）
    co_await db::bankDb()->execSqlCoro(
        "UPDATE user_session SET last_active_at = NOW(3) "
        "WHERE session_id = ? AND last_active_at < DATE_SUB(NOW(3), INTERVAL 60 SECOND)",
        row["session_id"].as<int64_t>());

    SessionInfo info;
    info.sessionId       = row["session_id"].as<int64_t>();
    info.sessionPublicId = row["session_public_id"].as<std::string>();
    info.userId          = row["user_id"].as<int64_t>();
    info.userPublicId    = row["user_public_id"].as<std::string>();
    info.username        = row["username"].as<std::string>();
    info.roleCode        = endpoint;
    info.endpoint        = endpoint;
    info.mustChangePassword = row["must_change_password"].as<bool>();
    co_return info;
}

drogon::Task<HttpResponsePtr> logout(const drogon::HttpRequestPtr& req)
{
    const auto attrs = req->attributes();
    const int64_t userId    = attrs->get<int64_t>("userId");
    const int64_t sessionId = attrs->get<int64_t>("sessionId");
    const std::string endpoint = attrs->get<std::string>("endpoint");
    const std::string sessionPublicId = attrs->get<std::string>("sessionPublicId");
    const std::string requestId = attrs->get<std::string>("requestId");

    try {
        // 数据归属：会话必须属于当前用户
        co_await db::bankDb()->execSqlCoro(
            "UPDATE user_session SET revoked_at = NOW(3) "
            "WHERE session_id = ? AND user_id = ? AND revoked_at IS NULL",
            sessionId, userId);

        audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = endpoint;
        e.actionType   = "LOGOUT";
        e.objectType   = "SESSION";
        e.objectId     = sessionPublicId;
        e.requestId    = requestId;
        e.ipAddress    = clientIp(req);
        e.result       = "SUCCESS";
        co_await audit::writeStandalone(e);

        Json::Value data;
        data["logged_out"] = true;
        auto resp = ok(data);
        resp->addCookie(makeSessionCookie(endpoint, "", 0));  // 立即过期
        co_return resp;
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "logout db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// B4：注册（FR-AUTH-01）
// =====================================================================
drogon::Task<HttpResponsePtr> registerUser(const drogon::HttpRequestPtr& req)
{
    std::string username, password, realName, idCard, phone, consentVersion;
    try {
        if (!originAllowed(req))
            co_return failAuto(err::kForbidden, "不允许的跨域请求");
        const auto& body = validate::jsonObject(req);
        username       = validate::requireString(body, "username", 4, 20, "用户名");
        password       = validate::requireString(body, "password", 8, 20, "登录密码");
        realName       = validate::requireString(body, "real_name", 2, 32, "姓名");
        idCard         = validate::requireString(body, "id_card", 18, 18, "身份证号");
        phone          = validate::requireString(body, "phone", 11, 11, "手机号");
        consentVersion = validate::requireString(body, "consent_version", 1, 16, "隐私条款版本");
        if (!identity::isValidUsername(username))
            throw validate::ValidationError("用户名须为 4-20 位字母、数字或下划线");
        if (!identity::isStrongPassword(password))
            throw validate::ValidationError("登录密码须为 8-20 位且同时包含字母与数字");
        if (!identity::isValidPhone(phone))
            throw validate::ValidationError("手机号格式不正确");
        idCard = identity::normalizeIdCard(idCard);
        if (!identity::isValidIdCard18(idCard))
            throw validate::ValidationError("身份证号校验位不合法");
        if (consentVersion != kPrivacyPolicyVersion)
            throw validate::ValidationError("请确认当前版本隐私条款（" +
                                            std::string(kPrivacyPolicyVersion) + "）");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }

    const std::string ip = clientIp(req);
    const std::string requestId = crypto::uuidV4();
    const std::string bidx = field::blindIndex(idCard);
    const std::string cipher = field::encryptIdCard(idCard);
    if (bidx.empty() || cipher.empty()) {
        LOG_ERROR << "field crypto unavailable on register";
        co_return failAuto(err::kInternalError, "服务器内部错误");
    }
    const std::string hash = security::hashPassword(password);
    if (hash.empty()) {
        LOG_ERROR << "password hash unavailable on register";
        co_return failAuto(err::kInternalError, "服务器内部错误");
    }

    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        // 唯一性：用户名 / 手机号 / 身份证盲索引（UNIQUE 兜底）
        auto dup = co_await tr->execSqlCoro(
            "SELECT username, phone, id_card_bidx FROM `user` "
            "WHERE username = ? OR phone = ? OR id_card_bidx = ?",
            username, phone, bidx);
        if (!dup.empty()) {
            const auto row = dup[0];
            std::string msg = "该身份证号已被注册";
            if (row["username"].as<std::string>() == username) msg = "用户名已存在";
            else if (row["phone"].as<std::string>() == phone) msg = "手机号已被注册";
            co_return failAuto(err::kConflict, msg);  // tr 析构回滚（无写操作）
        }
        const std::string publicId = crypto::uuidV4();
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO `user` "
            "(public_id, username, real_name, id_card_cipher, id_card_bidx, phone, status, must_change_password) "
            "VALUES (?, ?, ?, ?, ?, ?, 'ACTIVE', 0)",
            publicId, username, realName, cipher, bidx, phone);
        const int64_t userId = static_cast<int64_t>(ins.insertId());
        auto role = co_await tr->execSqlCoro(
            "SELECT role_id FROM role WHERE role_code = 'USER' AND status = 'ACTIVE'");
        if (role.empty()) {
            LOG_ERROR << "USER role missing";
            co_return failAuto(err::kInternalError, "服务器内部错误");
        }
        co_await tr->execSqlCoro(
            "INSERT INTO user_role (user_id, role_id, assigned_at) VALUES (?, ?, NOW(3))",
            userId, role[0]["role_id"].as<int64_t>());
        co_await tr->execSqlCoro(
            "INSERT INTO security_credential (user_id, credential_type, credential_hash, fail_count) "
            "VALUES (?, 'LOGIN', ?, 0)",
            userId, hash);
        co_await tr->execSqlCoro(
            "INSERT INTO privacy_consent (user_id, policy_version, consented_at, ip_address) "
            "VALUES (?, ?, NOW(3), ?)",
            userId, consentVersion, ip);

        audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = "USER";
        e.actionType   = "REGISTER";
        e.objectType   = "USER";
        e.objectId     = publicId;
        e.requestId    = requestId;
        e.ipAddress    = ip;
        e.result       = "SUCCESS";
        co_await audit::write(tr, e);

        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["public_id"] = publicId;
        data["username"]  = username;
        co_return ok(data);  // 不自动开户、不自动登录（FR-AUTH-01）
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "register db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// B4：修改登录密码（FR-AUTH-05；表 8-7 撤销全部会话）
// =====================================================================
drogon::Task<HttpResponsePtr> changeLoginPassword(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string oldPwd, newPwd, confirm;
    try {
        const auto& body = validate::jsonObject(req);
        oldPwd  = validate::requireString(body, "old_password", 1, 64, "原密码");
        newPwd  = validate::requireString(body, "new_password", 8, 20, "新密码");
        confirm = validate::requireString(body, "confirm_password", 8, 20, "确认新密码");
        if (newPwd != confirm)
            throw validate::ValidationError("两次输入的新密码不一致");
        if (!identity::isStrongPassword(newPwd))
            throw validate::ValidationError("新密码须为 8-20 位且同时包含字母与数字");
        if (newPwd == oldPwd)
            throw validate::ValidationError("新密码不能与原密码相同");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }

    const int threshold = co_await ConfigService::instance().getInt("login_fail_threshold", 5);
    const int lockMin   = co_await ConfigService::instance().getInt("login_lock_duration", 15);
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        int64_t lockLeft = 0;
        const auto chk = co_await checkCredential(tr, userId, "LOGIN", oldPwd,
                                                  threshold, lockMin, lockLeft);
        if (chk == CredCheck::Locked)
            co_return failAuto(err::kUnauthorized,
                               "密码错误次数过多，账号已锁定，请 " +
                                   std::to_string((lockLeft + 59) / 60) + " 分钟后重试");
        if (chk != CredCheck::Ok)
            co_return failAuto(err::kUnauthorized, "原密码错误");
        const std::string hash = security::hashPassword(newPwd);
        if (hash.empty())
            co_return failAuto(err::kInternalError, "服务器内部错误");
        co_await tr->execSqlCoro(
            "UPDATE security_credential SET credential_hash = ? "
            "WHERE user_id = ? AND credential_type = 'LOGIN'",
            hash, userId);
        co_await tr->execSqlCoro(
            "UPDATE `user` SET must_change_password = 0 WHERE user_id = ?", userId);
        // 表 8-7：修改登录密码 → 撤销全部会话，要求重新登录
        co_await tr->execSqlCoro(
            "UPDATE user_session SET revoked_at = NOW(3) "
            "WHERE user_id = ? AND revoked_at IS NULL",
            userId);
        audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = req->attributes()->get<std::string>("endpoint");
        e.actionType   = "PASSWORD_CHANGE";
        e.objectType   = "USER";
        e.objectId     = req->attributes()->get<std::string>("userPublicId");
        e.afterValue   = "all_sessions_revoked";
        e.requestId    = requestId;
        e.ipAddress    = clientIp(req);
        e.result       = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["relogin"] = true;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "change password db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// B4：交易密码设置/修改（FR-AUTH-06）
// =====================================================================
drogon::Task<HttpResponsePtr> changeTradePassword(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string newTrade, loginPwd, oldTrade;
    try {
        const auto& body = validate::jsonObject(req);
        newTrade = validate::requireString(body, "new_trade_password", 6, 6, "新交易密码");
        loginPwd = validate::optionalString(body, "login_password", 64, "登录密码");
        oldTrade = validate::optionalString(body, "old_trade_password", 6, "原交易密码");
        if (!identity::isValidTradePassword(newTrade))
            throw validate::ValidationError("交易密码须为 6 位数字");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }

    const auto [tradeThreshold, tradeLockMin] = co_await tradeLockParams();
    const int loginThreshold = co_await ConfigService::instance().getInt("login_fail_threshold", 5);
    const int loginLockMin   = co_await ConfigService::instance().getInt("login_lock_duration", 15);
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto exist = co_await tr->execSqlCoro(
            "SELECT credential_id FROM security_credential "
            "WHERE user_id = ? AND credential_type = 'TRADE'",
            userId);
        const bool isChange = !exist.empty();
        int64_t lockLeft = 0;
        if (isChange) {
            if (oldTrade.empty())
                co_return failAuto(err::kBadRequest, "修改交易密码须验证原交易密码");
            const auto chk = co_await checkCredential(tr, userId, "TRADE", oldTrade,
                                                      tradeThreshold, tradeLockMin, lockLeft);
            if (chk == CredCheck::Locked)
                co_return failAuto(err::kTradePwdError,
                                   "交易密码错误次数过多，已锁定，请 " +
                                       std::to_string((lockLeft + 59) / 60) + " 分钟后重试");
            if (chk != CredCheck::Ok)
                co_return failAuto(err::kTradePwdError, "原交易密码错误");
        } else {
            if (loginPwd.empty())
                co_return failAuto(err::kBadRequest, "首次设置交易密码须验证登录密码");
            const auto chk = co_await checkCredential(tr, userId, "LOGIN", loginPwd,
                                                      loginThreshold, loginLockMin, lockLeft);
            if (chk == CredCheck::Locked)
                co_return failAuto(err::kUnauthorized,
                                   "登录密码错误次数过多，账号已锁定，请 " +
                                       std::to_string((lockLeft + 59) / 60) + " 分钟后重试");
            if (chk != CredCheck::Ok)
                co_return failAuto(err::kUnauthorized, "登录密码错误");
        }
        // 交易密码不能与登录密码相同
        auto loginRow = co_await tr->execSqlCoro(
            "SELECT credential_hash FROM security_credential "
            "WHERE user_id = ? AND credential_type = 'LOGIN'",
            userId);
        if (!loginRow.empty() &&
            security::verifyPassword(newTrade, loginRow[0]["credential_hash"].as<std::string>()))
            co_return failAuto(err::kBadRequest, "交易密码不能与登录密码相同");
        if (!isChange && newTrade == loginPwd)
            co_return failAuto(err::kBadRequest, "交易密码不能与登录密码相同");

        const std::string hash = security::hashPassword(newTrade);
        if (hash.empty())
            co_return failAuto(err::kInternalError, "服务器内部错误");
        if (isChange)
            co_await tr->execSqlCoro(
                "UPDATE security_credential SET credential_hash = ?, fail_count = 0, lock_until = NULL "
                "WHERE user_id = ? AND credential_type = 'TRADE'",
                hash, userId);
        else
            co_await tr->execSqlCoro(
                "INSERT INTO security_credential (user_id, credential_type, credential_hash, fail_count) "
                "VALUES (?, 'TRADE', ?, 0)",
                userId, hash);

        audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = "USER";
        e.actionType   = isChange ? "TRADE_PWD_CHANGE" : "TRADE_PWD_SET";
        e.objectType   = "USER";
        e.objectId     = req->attributes()->get<std::string>("userPublicId");
        e.requestId    = requestId;
        e.ipAddress    = clientIp(req);
        e.result       = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["mode"] = isChange ? "changed" : "set";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "trade password db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// B4：会话列表 / 撤销（FR-PROF-04 / U-05）
// =====================================================================
drogon::Task<HttpResponsePtr> listSessions(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const int64_t currentSession = req->attributes()->get<int64_t>("sessionId");
    const int idleMin = co_await ConfigService::instance().getInt("session_idle_timeout", 30);
    try {
        auto rows = co_await db::bankDb()->execSqlCoro(
            "SELECT session_id, public_id, endpoint, ip_address, user_agent, "
            "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at, "
            "       DATE_FORMAT(last_active_at, '%Y-%m-%d %H:%i:%s') AS last_active_at, "
            "       DATE_FORMAT(expires_at, '%Y-%m-%d %H:%i:%s') AS expires_at "
            "FROM user_session "
            "WHERE user_id = ? AND revoked_at IS NULL AND expires_at > NOW(3) "
            "  AND last_active_at > DATE_SUB(NOW(3), INTERVAL ? MINUTE) "
            "ORDER BY created_at DESC",
            userId, idleMin);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"]      = row["public_id"].as<std::string>();
            item["endpoint"]       = row["endpoint"].as<std::string>();
            item["ip_address"]     = row["ip_address"].isNull() ? "" : row["ip_address"].as<std::string>();
            item["device_info"]    = row["user_agent"].isNull() ? "" : row["user_agent"].as<std::string>();
            item["created_at"]     = row["created_at"].as<std::string>();
            item["last_active_at"] = row["last_active_at"].as<std::string>();
            item["expires_at"]     = row["expires_at"].as<std::string>();
            item["is_current"]     = row["session_id"].as<int64_t>() == currentSession;
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        data["max_concurrent"] = 3;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "sessions db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> revokeSession(const drogon::HttpRequestPtr& req,
                                            const std::string& sessionPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const int64_t currentSession = req->attributes()->get<int64_t>("sessionId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT session_id FROM user_session "
            "WHERE public_id = ? AND user_id = ? AND revoked_at IS NULL",
            sessionPublicId, userId);
        if (r.empty())
            co_return failAuto(err::kForbidden, "无权访问该数据");
        if (r[0]["session_id"].as<int64_t>() == currentSession)
            co_return failAuto(err::kBadRequest, "当前会话请使用退出登录");
        co_await tr->execSqlCoro(
            "UPDATE user_session SET revoked_at = NOW(3) WHERE public_id = ? AND user_id = ?",
            sessionPublicId, userId);
        audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = req->attributes()->get<std::string>("endpoint");
        e.actionType   = "SESSION_REVOKE";
        e.objectType   = "SESSION";
        e.objectId     = sessionPublicId;
        e.requestId    = requestId;
        e.ipAddress    = clientIp(req);
        e.result       = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["revoked"] = true;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "revoke session db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<int> verifyLoginPassword(
    const std::shared_ptr<Transaction>& tr,
    int64_t userId,
    const std::string& password,
    int threshold,
    int lockMinutes,
    int64_t& lockSecondsLeft)
{
    const auto chk = co_await checkCredential(tr, userId, "LOGIN", password,
                                              threshold, lockMinutes, lockSecondsLeft);
    switch (chk) {
        case CredCheck::Ok:      co_return 0;
        case CredCheck::Locked:  co_return 2;
        case CredCheck::Missing: co_return 3;
        default:                 co_return 1;
    }
}

// =====================================================================
// B4：交易密码校验（B6 资金接口在自身事务内复用）
// =====================================================================
drogon::Task<int> verifyTradePassword(
    const std::shared_ptr<Transaction>& tr,
    int64_t userId,
    const std::string& tradePassword)
{
    const auto [threshold, lockMin] = co_await tradeLockParams();
    int64_t lockLeft = 0;
    const auto chk = co_await checkCredential(tr, userId, "TRADE", tradePassword,
                                              threshold, lockMin, lockLeft);
    switch (chk) {
        case CredCheck::Ok:      co_return 0;
        case CredCheck::Missing: co_return err::kNotFound;
        case CredCheck::Locked:  co_return err::kUnauthorized;
        default:                 co_return err::kTradePwdError;
    }
}

}  // namespace bank::auth