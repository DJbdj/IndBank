#include <drogon/drogon.h>

#include "services/InvestmentService.h"

/**
 * 理财与基金（接口清单 §3.7 / §3.8 / §3.13，CP3/C2）。
 * 理财：/wealth-products /wealth-orders /wealth-positions /wealth-orders/{id}/redeem /wealth-income
 * 基金：/funds /funds/{code}/nav /fund-orders /fund-positions
 * 管理端：/admin/wealth-products /admin/funds /admin/funds/{code}/nav
 * 基金对外标识用 fund_code（唯一业务码，D4 登记）；其余 {id} 为 public_id。
 */
class InvestmentController : public drogon::HttpController<InvestmentController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(InvestmentController::wealthProducts, "/api/v1/wealth-products", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::buyWealth, "/api/v1/wealth-orders", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::wealthPositions, "/api/v1/wealth-positions", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::redeemWealth, "/api/v1/wealth-orders/{id}/redeem", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::wealthIncome, "/api/v1/wealth-income", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::funds, "/api/v1/funds", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::fundNav, "/api/v1/funds/{code}/nav", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::fundOrder, "/api/v1/fund-orders", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::fundPositions, "/api/v1/fund-positions", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::fundOrders, "/api/v1/fund-orders", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(InvestmentController::adminWealth, "/api/v1/admin/wealth-products", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(InvestmentController::createWealth, "/api/v1/admin/wealth-products", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(InvestmentController::updateWealth, "/api/v1/admin/wealth-products/{id}", drogon::Put, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(InvestmentController::adminFunds, "/api/v1/admin/funds", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(InvestmentController::createFund, "/api/v1/admin/funds", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(InvestmentController::updateFund, "/api/v1/admin/funds/{code}", drogon::Put, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(InvestmentController::publishNav, "/api/v1/admin/funds/{code}/nav", drogon::Post, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> wealthProducts(const drogon::HttpRequestPtr req,
                                  std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> buyWealth(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> wealthPositions(const drogon::HttpRequestPtr req,
                                   std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> redeemWealth(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback,
                                std::string id);
    drogon::Task<> wealthIncome(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> funds(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> fundNav(const drogon::HttpRequestPtr req,
                           std::function<void(const drogon::HttpResponsePtr&)> callback,
                           std::string code);
    drogon::Task<> fundOrder(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> fundPositions(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> fundOrders(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminWealth(const drogon::HttpRequestPtr req,
                               std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> createWealth(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateWealth(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback,
                                std::string id);
    drogon::Task<> adminFunds(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> createFund(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateFund(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback,
                              std::string code);
    drogon::Task<> publishNav(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback,
                              std::string code);
};

drogon::Task<> InvestmentController::wealthProducts(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::listWealthProducts(req));
    co_return;
}

drogon::Task<> InvestmentController::buyWealth(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::buyWealth(req));
    co_return;
}

drogon::Task<> InvestmentController::wealthPositions(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::wealthPositions(req));
    co_return;
}

drogon::Task<> InvestmentController::redeemWealth(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::invest::redeemWealth(req, id));
    co_return;
}

drogon::Task<> InvestmentController::wealthIncome(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::wealthIncome(req));
    co_return;
}

drogon::Task<> InvestmentController::funds(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::listFunds(req));
    co_return;
}

drogon::Task<> InvestmentController::fundNav(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string code)
{
    callback(co_await bank::invest::fundNav(req, code));
    co_return;
}

drogon::Task<> InvestmentController::fundOrder(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::fundOrder(req));
    co_return;
}

drogon::Task<> InvestmentController::fundPositions(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::fundPositions(req));
    co_return;
}

drogon::Task<> InvestmentController::fundOrders(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::fundOrders(req));
    co_return;
}

drogon::Task<> InvestmentController::adminWealth(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::adminWealthProducts(req));
    co_return;
}

drogon::Task<> InvestmentController::createWealth(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::createWealthProduct(req));
    co_return;
}

drogon::Task<> InvestmentController::updateWealth(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::invest::updateWealthProduct(req, id));
    co_return;
}

drogon::Task<> InvestmentController::adminFunds(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::adminFunds(req));
    co_return;
}

drogon::Task<> InvestmentController::createFund(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::invest::createFund(req));
    co_return;
}

drogon::Task<> InvestmentController::updateFund(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string code)
{
    callback(co_await bank::invest::updateFund(req, code));
    co_return;
}

drogon::Task<> InvestmentController::publishNav(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string code)
{
    callback(co_await bank::invest::publishNav(req, code));
    co_return;
}