#include <drogon/drogon.h>

#include "services/CreditCardService.h"

/**
 * 信用卡闭环（接口清单 §3.9 / §3.13，CP4/C3）。
 * GET  /card-products                 卡产品
 * POST /credit-card-applications      申请（B5 审核框架 CREDIT_CARD）
 * GET  /credit-cards                  概览（脱敏）
 * GET  /credit-card-bills[/{id}/items] 账单/明细
 * POST /credit-card-payments          还款（幂等）
 * GET  /credit-card-transactions      卡交易记录
 * 管理端：/admin/card-products CRUD
 */
class CreditCardController : public drogon::HttpController<CreditCardController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(CreditCardController::products, "/api/v1/card-products", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CreditCardController::apply, "/api/v1/credit-card-applications", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(CreditCardController::myCards, "/api/v1/credit-cards", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CreditCardController::bills, "/api/v1/credit-card-bills", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CreditCardController::billItems, "/api/v1/credit-card-bills/{id}/items", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CreditCardController::repay, "/api/v1/credit-card-payments", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(CreditCardController::transactions, "/api/v1/credit-card-transactions", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CreditCardController::adminProducts, "/api/v1/admin/card-products", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(CreditCardController::createProduct, "/api/v1/admin/card-products", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(CreditCardController::updateProduct, "/api/v1/admin/card-products/{id}", drogon::Put, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> products(const drogon::HttpRequestPtr req,
                            std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> apply(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> myCards(const drogon::HttpRequestPtr req,
                           std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> bills(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> billItems(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback,
                             std::string id);
    drogon::Task<> repay(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> transactions(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminProducts(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> createProduct(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateProduct(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback,
                                 std::string id);
};

drogon::Task<> CreditCardController::products(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::listCardProducts(req));
    co_return;
}

drogon::Task<> CreditCardController::apply(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::apply(req));
    co_return;
}

drogon::Task<> CreditCardController::myCards(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::myCards(req));
    co_return;
}

drogon::Task<> CreditCardController::bills(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::bills(req));
    co_return;
}

drogon::Task<> CreditCardController::billItems(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::credit::billItems(req, id));
    co_return;
}

drogon::Task<> CreditCardController::repay(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::repay(req));
    co_return;
}

drogon::Task<> CreditCardController::transactions(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::cardTransactions(req));
    co_return;
}

drogon::Task<> CreditCardController::adminProducts(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::adminCardProducts(req));
    co_return;
}

drogon::Task<> CreditCardController::createProduct(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::credit::createCardProduct(req));
    co_return;
}

drogon::Task<> CreditCardController::updateProduct(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::credit::updateCardProduct(req, id));
    co_return;
}