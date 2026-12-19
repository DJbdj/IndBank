#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/IdentityRules.h"
#include "common/Mask.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/AuthService.h"
#include "services/FieldCrypto.h"
#include "services/PasswordService.h"

/**
 * 管理端 B4（接口清单 §3.13；全部 AuthFilter,AdminFilter）。
 * GET  /admin/users                  用户查询（keyword/status 筛选 + 分页）
 * GET  /admin/users/{id}             用户详情（脱敏）
 * PUT  /admin/users/{id}/status      启停用（不能停用自己；停用撤销全部会话；审计）
 * POST /admin/users/{id}/reset-password  重置登录密码（P1：一次性临时密码 + 首登改密）
 * GET  /admin/login-logs             全行登录日志（筛选 + 分页）
 * GET  /admin/audit-logs             操作/安全事件审计（筛选 + 分页）
 * 管理端按职能查询，资源不存在可区分 40401（报告 8.1.3）。
 */
class AdminController : public drogon::HttpController<AdminController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AdminController::users, "/api/v1/admin/users", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(AdminController::userDetail, "/api/v1/admin/users/{id}", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(AdminController::userStatus, "/api/v1/admin/users/{id}/status", drogon::Put, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(AdminController::resetPassword, "/api/v1/admin/users/{id}/reset-password", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(AdminController::loginLogs, "/api/v1/admin/login-logs", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(AdminController::auditLogs, "/api/v1/admin/audit-logs", drogon::Get, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> users(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> userDetail(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback,
                              std::string id);
    drogon::Task<> userStatus(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback,
                              std::string id);
    drogon::Task<> resetPassword(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback,
                                 std::string id);
    drogon::Task<> loginLogs(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> auditLogs(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
};

namespace {

// 生成一次性临时密码：12 位字母+数字（满足强度规则，线下告知）
std::string temporaryPassword()
{
    static const char* kAlphabet =
        "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnpqrstuvwxyz23456789";
    const std::string raw = bank::crypto::randomBytes(12);
    std::string out;
    out.reserve(12);
    for (char c : raw)
        out.push_back(kAlphabet[static_cast<unsigned char>(c) % 56]);
    // 保证同时含字母与数字（强度规则）
    out[0] = 'A';
    out[1] = '7';
    return out;
}

drogon::Task<int64_t> userIdByPublicId(const drogon::orm::DbClientPtr& db,
                                       const std::string& publicId)
{
    auto r = co_await db->execSqlCoro(
        "SELECT user_id FROM `user` WHERE public_id = ?", publicId);
    co_return r.empty() ? 0 : r[0]["user_id"].as<int64_t>();
}

}  // namespace

drogon::Task<> AdminController::users(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    bank::Paging pg;
    std::string keyword, status;
    try {
        pg = bank::Paging::fromRequest(req);
        keyword = req->getParameter("keyword");
        if (keyword.size() > 32)
            throw bank::validate::ValidationError("搜索词过长");
        status = bank::validate::queryEnum(req, "status", {"ACTIVE", "DISABLED", "LOCKED"}, "状态筛选");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }
    try {
        auto db = bank::db::bankDb();
        const std::string like = "%" + keyword + "%";
        int64_t total = 0;
        drogon::orm::Result rows(nullptr);
        if (keyword.empty() && status.empty()) {
            auto c = co_await db->execSqlCoro("SELECT COUNT(*) AS n FROM `user`");
            total = c[0]["n"].as<int64_t>();
            rows = co_await db->execSqlCoro(
                "SELECT public_id, username, real_name, phone, status, must_change_password, "
                "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at, "
                "       DATE_FORMAT(last_login_at, '%Y-%m-%d %H:%i:%s') AS last_login_at "
                "FROM `user` ORDER BY user_id ASC LIMIT ? OFFSET ?",
                pg.size, pg.offset());
        } else if (status.empty()) {
            auto c = co_await db->execSqlCoro(
                "SELECT COUNT(*) AS n FROM `user` WHERE username LIKE ? OR phone LIKE ? OR real_name LIKE ?",
                like, like, like);
            total = c[0]["n"].as<int64_t>();
            rows = co_await db->execSqlCoro(
                "SELECT public_id, username, real_name, phone, status, must_change_password, "
                "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at, "
                "       DATE_FORMAT(last_login_at, '%Y-%m-%d %H:%i:%s') AS last_login_at "
                "FROM `user` WHERE username LIKE ? OR phone LIKE ? OR real_name LIKE ? "
                "ORDER BY user_id ASC LIMIT ? OFFSET ?",
                like, like, like, pg.size, pg.offset());
        } else if (keyword.empty()) {
            auto c = co_await db->execSqlCoro(
                "SELECT COUNT(*) AS n FROM `user` WHERE status = ?", status);
            total = c[0]["n"].as<int64_t>();
            rows = co_await db->execSqlCoro(
                "SELECT public_id, username, real_name, phone, status, must_change_password, "
                "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at, "
                "       DATE_FORMAT(last_login_at, '%Y-%m-%d %H:%i:%s') AS last_login_at "
                "FROM `user` WHERE status = ? ORDER BY user_id ASC LIMIT ? OFFSET ?",
                status, pg.size, pg.offset());
        } else {
            auto c = co_await db->execSqlCoro(
                "SELECT COUNT(*) AS n FROM `user` WHERE status = ? "
                "AND (username LIKE ? OR phone LIKE ? OR real_name LIKE ?)",
                status, like, like, like);
            total = c[0]["n"].as<int64_t>();
            rows = co_await db->execSqlCoro(
                "SELECT public_id, username, real_name, phone, status, must_change_password, "
                "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at, "
                "       DATE_FORMAT(last_login_at, '%Y-%m-%d %H:%i:%s') AS last_login_at "
                "FROM `user` WHERE status = ? AND (username LIKE ? OR phone LIKE ? OR real_name LIKE ?) "
                "ORDER BY user_id ASC LIMIT ? OFFSET ?",
                status, like, like, like, pg.size, pg.offset());
        }
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"]            = row["public_id"].as<std::string>();
            item["username"]             = row["username"].as<std::string>();
            item["real_name"]            = bank::mask::name(row["real_name"].as<std::string>());
            item["phone"]                = bank::mask::phone(row["phone"].as<std::string>());
            item["status"]               = row["status"].as<std::string>();
            item["must_change_password"] = row["must_change_password"].as<bool>();
            item["created_at"]           = row["created_at"].as<std::string>();
            item["last_login_at"]        = row["last_login_at"].isNull()
                                               ? Json::Value() : Json::Value(row["last_login_at"].as<std::string>());
            list.append(item);
        }
        callback(bank::ok(bank::Paging::envelope(list, total, pg)));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin users db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> AdminController::userDetail(
    const drogon::HttpRequestPtr /*req*/,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    try {
        auto db = bank::db::bankDb();
        auto r = co_await db->execSqlCoro(
            "SELECT u.public_id, u.username, u.real_name, u.phone, u.status, u.must_change_password, "
            "       u.id_card_cipher, DATE_FORMAT(u.created_at, '%Y-%m-%d %H:%i:%s') AS created_at, "
            "       DATE_FORMAT(u.last_login_at, '%Y-%m-%d %H:%i:%s') AS last_login_at, "
            "       p.email, p.address, p.occupation "
            "FROM `user` u LEFT JOIN user_profile p ON p.user_id = u.user_id "
            "WHERE u.public_id = ?",
            id);
        if (r.empty()) {
            callback(bank::failAuto(bank::err::kNotFound, "用户不存在"));
            co_return;
        }
        const auto row = r[0];
        Json::Value data;
        data["public_id"]            = row["public_id"].as<std::string>();
        data["username"]             = row["username"].as<std::string>();
        data["real_name"]            = bank::mask::name(row["real_name"].as<std::string>());
        data["phone"]                = bank::mask::phone(row["phone"].as<std::string>());
        data["status"]               = row["status"].as<std::string>();
        data["must_change_password"] = row["must_change_password"].as<bool>();
        data["created_at"]           = row["created_at"].as<std::string>();
        data["last_login_at"]        = row["last_login_at"].isNull()
                                           ? Json::Value() : Json::Value(row["last_login_at"].as<std::string>());
        data["email"]      = row["email"].isNull() ? "" : row["email"].as<std::string>();
        data["address"]    = row["address"].isNull() ? "" : row["address"].as<std::string>();
        data["occupation"] = row["occupation"].isNull() ? "" : row["occupation"].as<std::string>();
        const std::string idPlain = bank::field::decryptIdCard(row["id_card_cipher"].as<std::string>());
        data["id_card"] = idPlain.empty() ? Json::Value() : Json::Value(bank::mask::idCard(idPlain));
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin user detail db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> AdminController::userStatus(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string status;
    try {
        const auto& body = bank::validate::jsonObject(req);
        status = bank::validate::requireEnum(body, "status", {"ACTIVE", "DISABLED"}, "目标状态");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }
    try {
        auto tr = co_await bank::db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT user_id, status FROM `user` WHERE public_id = ? FOR UPDATE", id);
        if (r.empty()) {
            callback(bank::failAuto(bank::err::kNotFound, "用户不存在"));
            co_return;
        }
        const int64_t targetId = r[0]["user_id"].as<int64_t>();
        const std::string oldStatus = r[0]["status"].as<std::string>();
        if (targetId == operatorId) {
            callback(bank::failAuto(bank::err::kBadRequest, "不能停用自己"));
            co_return;
        }
        if (oldStatus == status) {
            callback(bank::failAuto(bank::err::kStatusInvalid, "用户已处于目标状态"));
            co_return;
        }
        co_await tr->execSqlCoro(
            "UPDATE `user` SET status = ? WHERE user_id = ?", status, targetId);
        if (status == "DISABLED") {
            // FR-AUTH-09：停用立即失效所有会话
            co_await tr->execSqlCoro(
                "UPDATE user_session SET revoked_at = NOW(3) "
                "WHERE user_id = ? AND revoked_at IS NULL",
                targetId);
        } else if (oldStatus == "LOCKED" && status == "ACTIVE") {
            // 管理员解冻：同步清除登录凭据临时锁定计数；
            // 下方审计记录 before=LOCKED / after=ACTIVE 亦作为登录环境基线重置锚点
            co_await tr->execSqlCoro(
                "UPDATE security_credential SET fail_count = 0, lock_until = NULL "
                "WHERE user_id = ? AND credential_type = 'LOGIN'",
                targetId);
        }
        bank::audit::Entry e;
        e.operatorId   = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType   = "USER_STATUS";
        e.objectType   = "USER";
        e.objectId     = id;
        e.beforeValue  = oldStatus;
        e.afterValue   = status;
        e.requestId    = requestId;
        e.ipAddress    = bank::auth::clientIp(req);
        e.result       = "SUCCESS";
        co_await bank::audit::write(tr, e);
        const bool committed = co_await bank::db::commit(std::move(tr));
        if (!committed) {
            callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
            co_return;
        }
        Json::Value data;
        data["status"] = status;
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin user status db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> AdminController::resetPassword(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    try {
        auto tr = co_await bank::db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT user_id FROM `user` WHERE public_id = ? FOR UPDATE", id);
        if (r.empty()) {
            callback(bank::failAuto(bank::err::kNotFound, "用户不存在"));
            co_return;
        }
        const int64_t targetId = r[0]["user_id"].as<int64_t>();
        const std::string temp = temporaryPassword();
        const std::string hash = bank::security::hashPassword(temp);
        if (hash.empty()) {
            callback(bank::failAuto(bank::err::kInternalError, "服务器内部错误"));
            co_return;
        }
        co_await tr->execSqlCoro(
            "UPDATE security_credential SET credential_hash = ?, fail_count = 0, lock_until = NULL "
            "WHERE user_id = ? AND credential_type = 'LOGIN'",
            hash, targetId);
        co_await tr->execSqlCoro(
            "UPDATE `user` SET must_change_password = 1 WHERE user_id = ?", targetId);
        co_await tr->execSqlCoro(
            "UPDATE user_session SET revoked_at = NOW(3) "
            "WHERE user_id = ? AND revoked_at IS NULL",
            targetId);
        bank::audit::Entry e;
        e.operatorId   = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType   = "USER_PWD_RESET";
        e.objectType   = "USER";
        e.objectId     = id;
        e.afterValue   = "temporary_password_issued_offline";  // 审计不记录密码本身
        e.requestId    = requestId;
        e.ipAddress    = bank::auth::clientIp(req);
        e.result       = "SUCCESS";
        co_await bank::audit::write(tr, e);
        const bool committed = co_await bank::db::commit(std::move(tr));
        if (!committed) {
            callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
            co_return;
        }
        Json::Value data;
        data["temporary_password"] = temp;  // 仅本次响应一次性展示，线下告知
        data["must_change_password"] = true;
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin reset password db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> AdminController::loginLogs(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    bank::Paging pg;
    std::string keyword, result, loginType;
    try {
        pg = bank::Paging::fromRequest(req);
        keyword = req->getParameter("keyword");
        if (keyword.size() > 32)
            throw bank::validate::ValidationError("搜索词过长");
        result = bank::validate::queryEnum(req, "result", {"SUCCESS", "FAILED"}, "结果筛选");
        loginType = bank::validate::queryEnum(req, "login_type", {"USER", "ADMIN"}, "端别筛选");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }
    try {
        auto db = bank::db::bankDb();
        const std::string like = "%" + keyword + "%";
        // 固定占位符数 + 空值旁路（?='' 时该条件恒真）：全程参数绑定，
        // 不拼接用户输入； installed Drogon 的 execSqlCoro 无 vector 重载
        const std::string where =
            " WHERE username_attempt LIKE ? AND (result = ? OR ? = '') "
            "AND (login_type = ? OR ? = '')";
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM login_log" + where,
            like, result, result, loginType, loginType);
        const int64_t total = c[0]["n"].as<int64_t>();
        // LIMIT/OFFSET 为已校验整数（queryInt），以字面量拼接；
        // 预处理占位符绑字符串到 LIMIT 会被 MariaDB 拒绝
        const std::string limitClause =
            " ORDER BY created_at DESC, log_id DESC LIMIT " + std::to_string(pg.size) +
            " OFFSET " + std::to_string(pg.offset());
        auto rows = co_await db->execSqlCoro(
            "SELECT username_attempt, login_type, ip_address, device_info, result, fail_reason, "
            "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM login_log" + where + limitClause,
            like, result, result, loginType, loginType);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["username_attempt"] = row["username_attempt"].as<std::string>();
            item["login_type"]       = row["login_type"].as<std::string>();
            item["ip_address"]       = row["ip_address"].as<std::string>();
            item["device_info"]      = row["device_info"].isNull() ? "" : row["device_info"].as<std::string>();
            item["result"]           = row["result"].as<std::string>();
            item["fail_reason"]      = row["fail_reason"].isNull() ? "" : row["fail_reason"].as<std::string>();
            item["created_at"]       = row["created_at"].as<std::string>();
            list.append(item);
        }
        callback(bank::ok(bank::Paging::envelope(list, total, pg)));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin login-logs db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> AdminController::auditLogs(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    bank::Paging pg;
    std::string actionType, result, keyword;
    try {
        pg = bank::Paging::fromRequest(req);
        actionType = req->getParameter("action_type");
        if (actionType.size() > 32)
            throw bank::validate::ValidationError("事件类型过长");
        result = bank::validate::queryEnum(req, "result", {"SUCCESS", "FAILED"}, "结果筛选");
        keyword = req->getParameter("keyword");
        if (keyword.size() > 32)
            throw bank::validate::ValidationError("搜索词过长");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }
    try {
        auto db = bank::db::bankDb();
        const std::string like = "%" + keyword + "%";
        const std::string where =
            " WHERE (u.username LIKE ? OR a.object_id LIKE ?) "
            "AND (a.action_type = ? OR ? = '') AND (a.result = ? OR ? = '')";
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM audit_log a LEFT JOIN `user` u ON u.user_id = a.operator_id" + where,
            like, like, actionType, actionType, result, result);
        const int64_t total = c[0]["n"].as<int64_t>();
        const std::string limitClause =
            " ORDER BY a.created_at DESC, a.log_id DESC LIMIT " + std::to_string(pg.size) +
            " OFFSET " + std::to_string(pg.offset());
        auto rows = co_await db->execSqlCoro(
            "SELECT a.action_type, a.object_type, a.object_id, a.before_value, a.after_value, "
            "       a.result, a.ip_address, a.request_id, u.username AS operator_username, "
            "       DATE_FORMAT(a.created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM audit_log a LEFT JOIN `user` u ON u.user_id = a.operator_id" + where + limitClause,
            like, like, actionType, actionType, result, result);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["action_type"]       = row["action_type"].as<std::string>();
            item["object_type"]       = row["object_type"].as<std::string>();
            item["object_id"]         = row["object_id"].isNull() ? "" : row["object_id"].as<std::string>();
            item["before_value"]      = row["before_value"].isNull() ? "" : row["before_value"].as<std::string>();
            item["after_value"]       = row["after_value"].isNull() ? "" : row["after_value"].as<std::string>();
            item["result"]            = row["result"].as<std::string>();
            item["ip_address"]        = row["ip_address"].isNull() ? "" : row["ip_address"].as<std::string>();
            item["operator_username"] = row["operator_username"].isNull() ? "SYSTEM" : row["operator_username"].as<std::string>();
            item["created_at"]        = row["created_at"].as<std::string>();
            list.append(item);
        }
        callback(bank::ok(bank::Paging::envelope(list, total, pg)));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin audit-logs db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}