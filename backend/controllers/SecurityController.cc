#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/Paging.h"
#include "common/Validate.h"

/**
 * 安全中心查询（接口清单 §3.1，B3 最小闭环的「分页查询」演示接口）。
 * GET /api/v1/security/login-logs —— 本人登录记录（分页 + result 筛选）。
 * 数据归属：WHERE user_id 强制取会话值；不暴露内部 log_id（D4）。
 * 会话列表/撤销（/security/sessions）在 B4 实现。
 */
class SecurityController : public drogon::HttpController<SecurityController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(SecurityController::loginLogs, "/api/v1/security/login-logs",
                  drogon::Get, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> loginLogs(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
};

drogon::Task<> SecurityController::loginLogs(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    bank::Paging pg;
    std::string resultFilter;
    try {
        pg = bank::Paging::fromRequest(req);
        resultFilter = bank::validate::queryEnum(req, "result", {"SUCCESS", "FAILED"}, "结果筛选");
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }

    try {
        auto db = drogon::app().getDbClient("bank");
        int64_t total = 0;
        drogon::orm::Result rows(nullptr);
        if (resultFilter.empty()) {
            auto c = co_await db->execSqlCoro(
                "SELECT COUNT(*) AS n FROM login_log WHERE user_id = ?", userId);
            total = c[0]["n"].as<int64_t>();
            rows = co_await db->execSqlCoro(
                "SELECT username_attempt, login_type, ip_address, device_info, result, fail_reason, "
                "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
                "FROM login_log WHERE user_id = ? "
                "ORDER BY created_at DESC, log_id DESC LIMIT ? OFFSET ?",
                userId, pg.size, pg.offset());
        } else {
            auto c = co_await db->execSqlCoro(
                "SELECT COUNT(*) AS n FROM login_log WHERE user_id = ? AND result = ?",
                userId, resultFilter);
            total = c[0]["n"].as<int64_t>();
            rows = co_await db->execSqlCoro(
                "SELECT username_attempt, login_type, ip_address, device_info, result, fail_reason, "
                "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
                "FROM login_log WHERE user_id = ? AND result = ? "
                "ORDER BY created_at DESC, log_id DESC LIMIT ? OFFSET ?",
                userId, resultFilter, pg.size, pg.offset());
        }

        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["username_attempt"] = row["username_attempt"].as<std::string>();
            item["login_type"]       = row["login_type"].as<std::string>();
            item["ip_address"]       = row["ip_address"].as<std::string>();
            item["device_info"]      = row["device_info"].isNull()
                                           ? "" : row["device_info"].as<std::string>();
            item["result"]           = row["result"].as<std::string>();
            item["fail_reason"]      = row["fail_reason"].isNull()
                                           ? "" : row["fail_reason"].as<std::string>();
            item["created_at"]       = row["created_at"].as<std::string>();
            list.append(item);
        }
        callback(bank::ok(bank::Paging::envelope(list, total, pg)));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "login-logs db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}