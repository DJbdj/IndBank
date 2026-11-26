#include <drogon/drogon.h>

#include "services/FundService.h"

/**
 * 资金引擎 Part1（接口清单 §3.5 / §4.1，B6）。
 * POST /transfers/validate-recipient  收款账户校验（脱敏回显）
 * POST /transfers                     转账（幂等键必填；同事务扣款+入账+双流水）
 * GET  /transactions                  本人交易列表（筛选/分页）
 * GET  /transactions/{id}             本人交易详情/回单（含借贷双流水）
 */
class TransferController : public drogon::HttpController<TransferController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(TransferController::validateRecipient, "/api/v1/transfers/validate-recipient", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(TransferController::transfer, "/api/v1/transfers", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(TransferController::list, "/api/v1/transactions", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(TransferController::detail, "/api/v1/transactions/{id}", drogon::Get, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> validateRecipient(const drogon::HttpRequestPtr req,
                                     std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> transfer(const drogon::HttpRequestPtr req,
                            std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> list(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> detail(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback,
                          std::string id);
};

drogon::Task<> TransferController::validateRecipient(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fund::validateRecipient(req));
    co_return;
}

drogon::Task<> TransferController::transfer(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fund::transfer(req));
    co_return;
}

drogon::Task<> TransferController::list(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fund::listTransactions(req));
    co_return;
}

drogon::Task<> TransferController::detail(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::fund::transactionDetail(req, id));
    co_return;
}