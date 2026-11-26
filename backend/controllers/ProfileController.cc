#include <drogon/drogon.h>

#include <algorithm>
#include <chrono>
#include <ctime>

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/IdentityRules.h"
#include "common/Mask.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/AuthService.h"
#include "services/ConfigService.h"
#include "services/FieldCrypto.h"

/**
 * 个人资料（接口清单 §3.2，FR-PROF-01/02/03）。
 * GET  /api/v1/profile              本人资料（脱敏）+ 安全状态；兼作会话恢复探针
 * PUT  /api/v1/profile              非关键资料；手机号修改需登录密码验证并留痕
 * POST /api/v1/profile/realname-change  实名变更申请（P2，走审核；通过前保留原信息）
 * 姓名/身份证不可直接修改（FR-PROF-02）；数据归属一律取会话 userId。
 */
class ProfileController : public drogon::HttpController<ProfileController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(ProfileController::getProfile, "/api/v1/profile", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(ProfileController::putProfile, "/api/v1/profile", drogon::Put, "AuthFilter");
    ADD_METHOD_TO(ProfileController::realnameChange, "/api/v1/profile/realname-change",
                  drogon::Post, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> getProfile(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> putProfile(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> realnameChange(const drogon::HttpRequestPtr req,
                                  std::function<void(const drogon::HttpResponsePtr&)> callback);
};

drogon::Task<> ProfileController::getProfile(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = drogon::app().getDbClient("bank");
        auto r = co_await db->execSqlCoro(
            "SELECT u.public_id, u.username, u.real_name, u.phone, u.status, "
            "       u.must_change_password, u.id_card_cipher, "
            "       DATE_FORMAT(u.last_login_at, '%Y-%m-%d %H:%i:%s') AS last_login_at, "
            "       DATE_FORMAT(u.created_at, '%Y-%m-%d %H:%i:%s') AS created_at, "
            "       p.email, p.address, p.occupation, "
            "       (SELECT COUNT(*) FROM security_credential c "
            "         WHERE c.user_id = u.user_id AND c.credential_type = 'TRADE') AS has_trade, "
            "       (SELECT DATE_FORMAT(c.lock_until, '%Y-%m-%d %H:%i:%s') FROM security_credential c "
            "         WHERE c.user_id = u.user_id AND c.credential_type = 'TRADE') AS trade_lock, "
            "       (SELECT DATE_FORMAT(c.updated_at, '%Y-%m-%d %H:%i:%s') FROM security_credential c "
            "         WHERE c.user_id = u.user_id AND c.credential_type = 'LOGIN') AS login_updated, "
            "       (SELECT COUNT(*) FROM approval_record a "
            "         WHERE a.biz_type = 'REAL_NAME_CHANGE' AND a.biz_id = u.user_id "
            "           AND a.result = 'PENDING') AS realname_pending "
            "FROM `user` u LEFT JOIN user_profile p ON p.user_id = u.user_id "
            "WHERE u.user_id = ?",
            userId);
        if (r.empty()) {
            callback(bank::failAuto(bank::err::kForbidden, "无权访问该数据"));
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
        data["last_login_at"]        = row["last_login_at"].isNull()
                                           ? Json::Value() : Json::Value(row["last_login_at"].as<std::string>());
        data["created_at"]           = row["created_at"].as<std::string>();
        data["email"]      = row["email"].isNull() ? "" : row["email"].as<std::string>();
        data["address"]    = row["address"].isNull() ? "" : row["address"].as<std::string>();
        data["occupation"] = row["occupation"].isNull() ? "" : row["occupation"].as<std::string>();
        data["role"]       = req->attributes()->get<std::string>("roleCode");
        // 身份证：解密后脱敏；seed 占位密文解密失败 → null（前端展示占位说明）
        const std::string idPlain = bank::field::decryptIdCard(row["id_card_cipher"].as<std::string>());
        data["id_card"] = idPlain.empty() ? Json::Value()
                                          : Json::Value(bank::mask::idCard(idPlain));
        data["realname_status"] = row["realname_pending"].as<int64_t>() > 0
                                      ? "CHANGE_PENDING" : "VERIFIED";
        Json::Value security;
        security["has_trade_password"] = row["has_trade"].as<int64_t>() > 0;
        security["trade_locked_until"] = row["trade_lock"].isNull()
                                             ? Json::Value() : Json::Value(row["trade_lock"].as<std::string>());
        security["login_password_updated_at"] = row["login_updated"].isNull()
                                             ? Json::Value() : Json::Value(row["login_updated"].as<std::string>());
        data["security"] = security;
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "profile db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> ProfileController::putProfile(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string email, address, occupation, phone, loginPwd;
    try {
        const auto& body = bank::validate::jsonObject(req);
        email      = bank::validate::optionalString(body, "email", 64, "邮箱");
        address    = bank::validate::optionalString(body, "address", 128, "地址");
        occupation = bank::validate::optionalString(body, "occupation", 32, "职业");
        phone      = bank::validate::optionalString(body, "phone", 11, "手机号");
        loginPwd   = bank::validate::optionalString(body, "login_password", 64, "登录密码");
        if (!email.empty() && !bank::identity::isValidEmail(email))
            throw bank::validate::ValidationError("邮箱格式不正确");
        if (!phone.empty() && !bank::identity::isValidPhone(phone))
            throw bank::validate::ValidationError("手机号格式不正确");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }

    const int threshold = co_await bank::ConfigService::instance().getInt("login_fail_threshold", 5);
    const int lockMin   = co_await bank::ConfigService::instance().getInt("login_lock_duration", 15);
    try {
        auto tr = co_await bank::db::bankDb()->newTransactionCoro();
        auto cur = co_await tr->execSqlCoro(
            "SELECT phone FROM `user` WHERE user_id = ?", userId);
        if (cur.empty()) {
            callback(bank::failAuto(bank::err::kForbidden, "无权访问该数据"));
            co_return;
        }
        const std::string oldPhone = cur[0]["phone"].as<std::string>();
        bool phoneChanged = false;
        if (!phone.empty() && phone != oldPhone) {
            // FR-PROF-02：手机号修改需登录密码验证并记录
            if (loginPwd.empty())
                throw bank::validate::ValidationError("修改手机号须验证登录密码");
            auto dup = co_await tr->execSqlCoro(
                "SELECT user_id FROM `user` WHERE phone = ? AND user_id <> ?", phone, userId);
            if (!dup.empty()) {
                callback(bank::failAuto(bank::err::kConflict, "手机号已被注册"));
                co_return;
            }
            int64_t lockLeft = 0;
            const int chk = co_await bank::auth::verifyLoginPassword(
                tr, userId, loginPwd, threshold, lockMin, lockLeft);
            if (chk != 0) {
                callback(bank::failAuto(bank::err::kUnauthorized,
                                        chk == 2 ? "登录密码错误次数过多，账号已锁定，请稍后重试"
                                                 : "登录密码错误"));
                co_return;
            }
            co_await tr->execSqlCoro(
                "UPDATE `user` SET phone = ? WHERE user_id = ?", phone, userId);
            phoneChanged = true;
        }
        co_await tr->execSqlCoro(
            "INSERT INTO user_profile (user_id, email, address, occupation) "
            "VALUES (?, ?, ?, ?) "
            "ON DUPLICATE KEY UPDATE email = VALUES(email), address = VALUES(address), "
            "                        occupation = VALUES(occupation)",
            userId,
            email.empty() ? std::optional<std::string>{} : std::optional<std::string>{email},
            address.empty() ? std::optional<std::string>{} : std::optional<std::string>{address},
            occupation.empty() ? std::optional<std::string>{} : std::optional<std::string>{occupation});

        bank::audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = "USER";
        e.actionType   = phoneChanged ? "PHONE_CHANGE" : "PROFILE_UPDATE";
        e.objectType   = "USER";
        e.objectId     = req->attributes()->get<std::string>("userPublicId");
        if (phoneChanged) {
            e.beforeValue = bank::mask::phone(oldPhone);
            e.afterValue  = bank::mask::phone(phone);
        }
        e.requestId = requestId;
        e.ipAddress = bank::auth::clientIp(req);
        e.result    = "SUCCESS";
        co_await bank::audit::write(tr, e);
        const bool committed = co_await bank::db::commit(std::move(tr));
        if (!committed) {
            callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
            co_return;
        }
        Json::Value data;
        data["updated"] = true;
        data["phone_changed"] = phoneChanged;
        callback(bank::ok(data));
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "put profile db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> ProfileController::realnameChange(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string newName, newId, reason, proof;
    try {
        const auto& body = bank::validate::jsonObject(req);
        newName = bank::validate::requireString(body, "new_real_name", 2, 32, "新姓名");
        newId   = bank::validate::requireString(body, "new_id_card", 18, 18, "新身份证号");
        reason  = bank::validate::requireString(body, "reason", 1, 128, "变更原因");
        proof   = bank::validate::requireString(body, "proof_description", 1, 128, "证明材料描述");
        newId = bank::identity::normalizeIdCard(newId);
        if (!bank::identity::isValidIdCard18(newId))
            throw bank::validate::ValidationError("身份证号校验位不合法");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }
    const std::string bidx = bank::field::blindIndex(newId);
    const std::string cipher = bank::field::encryptIdCard(newId);
    if (bidx.empty() || cipher.empty()) {
        callback(bank::failAuto(bank::err::kInternalError, "服务器内部错误"));
        co_return;
    }

    try {
        auto tr = co_await bank::db::bankDb()->newTransactionCoro();
        auto dup = co_await tr->execSqlCoro(
            "SELECT user_id FROM `user` WHERE id_card_bidx = ? AND user_id <> ?", bidx, userId);
        if (!dup.empty()) {
            callback(bank::failAuto(bank::err::kConflict, "该身份证号已被其他账号使用"));
            co_return;
        }
        auto pending = co_await tr->execSqlCoro(
            "SELECT approval_id, result FROM approval_record "
            "WHERE biz_type = 'REAL_NAME_CHANGE' AND biz_id = ?",
            userId);
        if (!pending.empty() && pending[0]["result"].as<std::string>() == "PENDING") {
            callback(bank::failAuto(bank::err::kConflict, "已有待审核的实名变更申请"));
            co_return;
        }
        // apply_detail 承载申请数据（无独立申请表）；密文以 hex 存放供 B5 审核落库
        Json::Value detail;
        detail["new_real_name"]       = newName;
        detail["new_id_card_cipher"]  = bank::crypto::toHex(cipher);
        detail["new_id_card_bidx"]    = bidx;
        detail["new_id_card_masked"]  = bank::mask::idCard(newId);
        detail["reason"]              = reason;
        detail["proof_description"]   = proof;
        Json::StreamWriterBuilder wb;
        wb["indentation"] = "";
        const std::string detailJson = Json::writeString(wb, detail);

        if (pending.empty()) {
            auto seq = co_await tr->execSqlCoro("SELECT NEXT VALUE FOR seq_apv AS n");
            const std::string no = "APV" + [] {
                const auto now = std::chrono::system_clock::now();
                const std::time_t t = std::chrono::system_clock::to_time_t(now);
                std::tm tm{};
                localtime_r(&t, &tm);
                char buf[16];
                std::strftime(buf, sizeof(buf), "%Y%m%d", &tm);
                return std::string(buf);
            }() + [&]{
                const int64_t n = seq[0]["n"].as<int64_t>();
                std::string s = std::to_string(n);
                return std::string(8 - std::min<size_t>(8, s.size()), '0') + s;
            }();
            co_await tr->execSqlCoro(
                "INSERT INTO approval_record "
                "(public_id, approval_no, biz_type, biz_id, apply_detail, applicant_id, result, applied_at) "
                "VALUES (?, ?, 'REAL_NAME_CHANGE', ?, ?, ?, 'PENDING', NOW(3))",
                bank::crypto::uuidV4(), no, userId, detailJson, userId);
        } else {
            // 历史已终审：重新提交更新同一条 1:1 记录（历史留痕在 audit_log）
            co_await tr->execSqlCoro(
                "UPDATE approval_record SET apply_detail = ?, result = 'PENDING', reason = NULL, "
                "       approver_id = NULL, reviewed_at = NULL, applied_at = NOW(3) "
                "WHERE biz_type = 'REAL_NAME_CHANGE' AND biz_id = ?",
                detailJson, userId);
        }
        bank::audit::Entry e;
        e.operatorId   = userId;
        e.operatorRole = "USER";
        e.actionType   = "REALNAME_APPLY";
        e.objectType   = "USER";
        e.objectId     = req->attributes()->get<std::string>("userPublicId");
        e.afterValue   = bank::mask::name(newName) + "/" + bank::mask::idCard(newId);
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
        data["submitted"] = true;
        data["status"] = "PENDING";
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "realname change db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}