#include "services/AuthService.h"

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Mask.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/ConfigService.h"
#include "services/PasswordService.h"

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

        // ---- 账号状态（密码正确后才暴露，防枚举）----
        if (u["status"].as<std::string>() != "ACTIVE") {
            co_return co_await loginFailure(std::move(tr), userId, username, endpoint, ip, ua,
                                            "DISABLED", err::kForbidden,
                                            "账号已停用或锁定，请联系管理员", requestId);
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
        co_await insertLoginLog(tr, userId, username, endpoint, ip, ua, "SUCCESS", "");

        audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = endpoint;
        e.actionType   = "LOGIN";
        e.objectType   = "SESSION";
        e.objectId     = sessionPublicId;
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
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "login db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
    catch (const std::exception& e) {
        LOG_ERROR << "login error: " << e.what();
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
        "       u.public_id AS user_public_id, u.username "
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

}  // namespace bank::auth