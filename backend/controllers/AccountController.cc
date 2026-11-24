#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/Mask.h"
#include "common/Paging.h"
#include "common/Validate.h"

/**
 * 账户查询（接口清单 §3.3，B3 只实现只读列表；开户/挂失/销户在 B5）。
 * GET /api/v1/accounts —— 本人账户列表（分页）。
 * 金额一律 DECIMAL 字符串直传（AGENTS §4）；可用余额 = balance - frozen_amount
 * 由 SQL 计算（DECIMAL 精确运算），不做任何浮点运算。
 * 账号脱敏在序列化层统一处理（报告 8.5），完整值仅 B5 reveal 接口。
 */
class AccountController : public drogon::HttpController<AccountController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AccountController::list, "/api/v1/accounts", drogon::Get, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> list(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
};

drogon::Task<> AccountController::list(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    bank::Paging pg;
    try {
        pg = bank::Paging::fromRequest(req);
    }
    catch (const bank::validate::ValidationError& e) {
        callback(bank::failAuto(bank::err::kBadRequest, e.what()));
        co_return;
    }

    try {
        auto db = drogon::app().getDbClient("bank");
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM bank_account WHERE user_id = ?", userId);
        const int64_t total = c[0]["n"].as<int64_t>();
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, account_no, currency_code, balance, frozen_amount, "
            "       (balance - frozen_amount) AS available_amount, status, account_alias, "
            "       default_marker, DATE_FORMAT(opened_at, '%Y-%m-%d %H:%i:%s') AS opened_at "
            "FROM bank_account WHERE user_id = ? "
            "ORDER BY default_marker DESC, opened_at ASC LIMIT ? OFFSET ?",
            userId, pg.size, pg.offset());

        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"]        = row["public_id"].as<std::string>();
            item["account_no"]       = bank::mask::cardNo(row["account_no"].as<std::string>());
            item["currency_code"]    = row["currency_code"].as<std::string>();
            item["balance"]          = row["balance"].as<std::string>();
            item["frozen_amount"]    = row["frozen_amount"].as<std::string>();
            item["available_amount"] = row["available_amount"].as<std::string>();
            item["status"]           = row["status"].as<std::string>();
            item["account_alias"]    = row["account_alias"].isNull()
                                           ? "" : row["account_alias"].as<std::string>();
            item["is_default"]       = !row["default_marker"].isNull();
            item["opened_at"]        = row["opened_at"].as<std::string>();
            list.append(item);
        }
        callback(bank::ok(bank::Paging::envelope(list, total, pg)));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "accounts db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}