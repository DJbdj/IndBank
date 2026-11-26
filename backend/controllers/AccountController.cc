#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/Mask.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "services/AccountService.h"

/**
 * 账户与开户申请（接口清单 §3.3，B5）。
 * GET  /accounts                    本人账户列表（B3 起）
 * POST /account-applications        开户申请（B5）
 * GET  /account-applications        本人申请状态（B5）
 * GET  /accounts/{id}               账户详情（脱敏，B5）
 * PUT  /accounts/{id}/default       默认账户/别名（B5）
 * POST /accounts/{id}/close         销户申请（B5，走审核）
 * 管理侧：PUT /admin/accounts/{id}/freeze（原因必填）/ unfreeze（发起解冻审核）
 * 金额一律 Decimal 字符串；可用余额由 SQL 计算；账号脱敏序列化层统一。
 */
class AccountController : public drogon::HttpController<AccountController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AccountController::list, "/api/v1/accounts", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(AccountController::applyOpen, "/api/v1/account-applications", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(AccountController::listApplications, "/api/v1/account-applications", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(AccountController::detail, "/api/v1/accounts/{id}", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(AccountController::setDefaultAlias, "/api/v1/accounts/{id}/default", drogon::Put, "AuthFilter");
    ADD_METHOD_TO(AccountController::applyClose, "/api/v1/accounts/{id}/close", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(AccountController::adminList, "/api/v1/admin/accounts", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(AccountController::freeze, "/api/v1/admin/accounts/{id}/freeze", drogon::Put, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(AccountController::initUnfreeze, "/api/v1/admin/accounts/{id}/unfreeze", drogon::Put, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> list(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> applyOpen(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> listApplications(const drogon::HttpRequestPtr req,
                                    std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> detail(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback,
                          std::string id);
    drogon::Task<> setDefaultAlias(const drogon::HttpRequestPtr req,
                                   std::function<void(const drogon::HttpResponsePtr&)> callback,
                                   std::string id);
    drogon::Task<> applyClose(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback,
                              std::string id);
    drogon::Task<> adminList(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> freeze(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback,
                          std::string id);
    drogon::Task<> initUnfreeze(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback,
                                std::string id);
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
            "ORDER BY default_marker DESC, opened_at ASC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId);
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

drogon::Task<> AccountController::applyOpen(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::account::applyOpen(req));
    co_return;
}

drogon::Task<> AccountController::listApplications(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::account::listApplications(req));
    co_return;
}

drogon::Task<> AccountController::detail(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::detail(req, id));
    co_return;
}

drogon::Task<> AccountController::setDefaultAlias(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::setDefaultAlias(req, id));
    co_return;
}

drogon::Task<> AccountController::applyClose(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::applyClose(req, id));
    co_return;
}

drogon::Task<> AccountController::adminList(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::account::adminList(req));
    co_return;
}

drogon::Task<> AccountController::freeze(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::freeze(req, id));
    co_return;
}

drogon::Task<> AccountController::initUnfreeze(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::initUnfreeze(req, id));
    co_return;
}