#include <drogon/drogon.h>

#include "services/DepositService.h"

/**
 * 存款业务（接口清单 §3.6 / §3.13，CP2/C1）。
 * GET  /deposit-products           产品列表
 * POST /deposits                   定期存入（幂等）
 * GET  /deposits                   合同列表
 * POST /deposits/{id}/early-withdraw | /withdraw   支取（幂等）
 * GET  /deposits/{id}/interest     利息记录
 * 管理端：/admin/deposit-products CRUD
 */
class DepositController : public drogon::HttpController<DepositController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(DepositController::products, "/api/v1/deposit-products", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(DepositController::open, "/api/v1/deposits", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(DepositController::list, "/api/v1/deposits", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(DepositController::earlyWithdraw, "/api/v1/deposits/{id}/early-withdraw", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(DepositController::withdraw, "/api/v1/deposits/{id}/withdraw", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(DepositController::interest, "/api/v1/deposits/{id}/interest", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(DepositController::adminProducts, "/api/v1/admin/deposit-products", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(DepositController::createProduct, "/api/v1/admin/deposit-products", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(DepositController::updateProduct, "/api/v1/admin/deposit-products/{id}", drogon::Put, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> products(const drogon::HttpRequestPtr req,
                            std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> open(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> list(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> earlyWithdraw(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback,
                                 std::string id);
    drogon::Task<> withdraw(const drogon::HttpRequestPtr req,
                            std::function<void(const drogon::HttpResponsePtr&)> callback,
                            std::string id);
    drogon::Task<> interest(const drogon::HttpRequestPtr req,
                            std::function<void(const drogon::HttpResponsePtr&)> callback,
                            std::string id);
    drogon::Task<> adminProducts(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> createProduct(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateProduct(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback,
                                 std::string id);
};

drogon::Task<> DepositController::products(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::deposit::listProducts(req));
    co_return;
}

drogon::Task<> DepositController::open(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::deposit::openDeposit(req));
    co_return;
}

drogon::Task<> DepositController::list(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::deposit::listContracts(req));
    co_return;
}

drogon::Task<> DepositController::earlyWithdraw(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::deposit::earlyWithdraw(req, id));
    co_return;
}

drogon::Task<> DepositController::withdraw(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::deposit::withdraw(req, id));
    co_return;
}

drogon::Task<> DepositController::interest(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::deposit::interestRecords(req, id));
    co_return;
}

drogon::Task<> DepositController::adminProducts(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::deposit::adminProducts(req));
    co_return;
}

drogon::Task<> DepositController::createProduct(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::deposit::createProduct(req));
    co_return;
}

drogon::Task<> DepositController::updateProduct(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::deposit::updateProduct(req, id));
    co_return;
}