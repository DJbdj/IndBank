#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuthService.h"

/**
 * 隐私与授权（接口清单 §3.2，FR-PROF-05）。
 * GET  /api/v1/privacy/consent  当前条款文本 + 本人确认历史
 * POST /api/v1/privacy/consent  确认当前版本（重复确认幂等）
 * 条款文本为演示版常量；版本演进时更新 kPrivacyPolicyVersion 并保留历史记录。
 */
class PrivacyController : public drogon::HttpController<PrivacyController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(PrivacyController::getConsent, "/api/v1/privacy/consent", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(PrivacyController::postConsent, "/api/v1/privacy/consent", drogon::Post, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> getConsent(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> postConsent(const drogon::HttpRequestPtr req,
                               std::function<void(const drogon::HttpResponsePtr&)> callback);
};

namespace {

const char* kPolicyText =
    "IndBank 演示系统隐私与授权说明（v1.0）：\n"
    "1. 采集范围：注册与业务办理所需的用户名、姓名、身份证号、手机号及交易记录；"
    "身份证号加密存储，页面与日志仅展示脱敏值。\n"
    "2. 使用目的：仅用于本课程设计演示系统的身份认证、业务办理与安全审计，"
    "不涉及真实资金，不向任何第三方提供。\n"
    "3. 保留期限：登录与审计记录保留至少 1 年；会话过期后按清理任务物理清除；"
    "已发生的资金交易记录永久保留（冲正处理，不物理删除）。\n"
    "4. 您的权利：可查看本人资料与确认历史；非关键资料可自行修改；"
    "实名信息变更须提交审核。演示数据均为虚构。";

}  // namespace

drogon::Task<> PrivacyController::getConsent(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto rows = co_await bank::db::bankDb()->execSqlCoro(
            "SELECT policy_version, DATE_FORMAT(consented_at, '%Y-%m-%d %H:%i:%s') AS consented_at "
            "FROM privacy_consent WHERE user_id = ? ORDER BY consented_at DESC",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["policy_version"] = row["policy_version"].as<std::string>();
            item["consented_at"]   = row["consented_at"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["current_version"] = bank::auth::kPrivacyPolicyVersion;
        data["policy_text"]     = kPolicyText;
        data["consents"]        = list;
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "privacy consent db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}

drogon::Task<> PrivacyController::postConsent(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    std::string version;
    try {
        const auto& body = bank::validate::jsonObject(req);
        version = bank::validate::requireString(body, "policy_version", 1, 16, "隐私条款版本");
        if (version != bank::auth::kPrivacyPolicyVersion)
            throw bank::validate::ValidationError("仅可确认当前版本条款（" +
                                            std::string(bank::auth::kPrivacyPolicyVersion) + "）");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }
    try {
        auto tr = co_await bank::db::bankDb()->newTransactionCoro();
        co_await tr->execSqlCoro(
            "INSERT IGNORE INTO privacy_consent (user_id, policy_version, consented_at, ip_address) "
            "VALUES (?, ?, NOW(3), ?)",
            userId, version, bank::auth::clientIp(req));
        const bool committed = co_await bank::db::commit(std::move(tr));
        if (!committed) {
            callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
            co_return;
        }
        Json::Value data;
        data["consented"] = true;
        data["policy_version"] = version;
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "privacy post db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}