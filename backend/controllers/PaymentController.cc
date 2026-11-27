#include <drogon/drogon.h>

#include "services/PaymentService.h"

/**
 * 资金引擎 Part2（接口清单 §3.3/§3.4/§3.5/§3.13，CP1）。
 * POST /accounts/{id}/simulated-deposit  模拟入金（幂等）
 * POST /payments                         商户消费（借记/信用双通道，幂等）
 * GET  /merchants                        模拟商户列表
 * GET/PUT /limits、GET /limits/usage     限额查询/调整/使用统计
 * 管理端：/admin/merchants CRUD、/admin/limits 配置
 */
class PaymentController : public drogon::HttpController<PaymentController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(PaymentController::simulatedDeposit, "/api/v1/accounts/{id}/simulated-deposit", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(PaymentController::pay, "/api/v1/payments", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(PaymentController::merchants, "/api/v1/merchants", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(PaymentController::limits, "/api/v1/limits", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(PaymentController::updateLimit, "/api/v1/limits", drogon::Put, "AuthFilter");
    ADD_METHOD_TO(PaymentController::usage, "/api/v1/limits/usage", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(PaymentController::adminMerchants, "/api/v1/admin/merchants", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(PaymentController::createMerchant, "/api/v1/admin/merchants", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(PaymentController::updateMerchant, "/api/v1/admin/merchants/{id}", drogon::Put, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(PaymentController::adminLimits, "/api/v1/admin/limits", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(PaymentController::updateLimitConfig, "/api/v1/admin/limits/{type}", drogon::Put, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> simulatedDeposit(const drogon::HttpRequestPtr req,
                                    std::function<void(const drogon::HttpResponsePtr&)> callback,
                                    std::string id);
    drogon::Task<> pay(const drogon::HttpRequestPtr req,
                       std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> merchants(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> limits(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateLimit(const drogon::HttpRequestPtr req,
                               std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> usage(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminMerchants(const drogon::HttpRequestPtr req,
                                  std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> createMerchant(const drogon::HttpRequestPtr req,
                                  std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateMerchant(const drogon::HttpRequestPtr req,
                                  std::function<void(const drogon::HttpResponsePtr&)> callback,
                                  std::string id);
    drogon::Task<> adminLimits(const drogon::HttpRequestPtr req,
                               std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateLimitConfig(const drogon::HttpRequestPtr req,
                                     std::function<void(const drogon::HttpResponsePtr&)> callback,
                                     std::string type);
};

drogon::Task<> PaymentController::simulatedDeposit(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::payment::simulatedDeposit(req, id));
    co_return;
}

drogon::Task<> PaymentController::pay(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::pay(req));
    co_return;
}

drogon::Task<> PaymentController::merchants(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::listMerchants(req));
    co_return;
}

drogon::Task<> PaymentController::limits(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::listLimits(req));
    co_return;
}

drogon::Task<> PaymentController::updateLimit(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::updateLimit(req));
    co_return;
}

drogon::Task<> PaymentController::usage(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::limitUsage(req));
    co_return;
}

drogon::Task<> PaymentController::adminMerchants(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::adminMerchants(req));
    co_return;
}

drogon::Task<> PaymentController::createMerchant(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::createMerchant(req));
    co_return;
}

drogon::Task<> PaymentController::updateMerchant(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::payment::updateMerchant(req, id));
    co_return;
}

drogon::Task<> PaymentController::adminLimits(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::payment::adminLimits(req));
    co_return;
}

drogon::Task<> PaymentController::updateLimitConfig(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string type)
{
    callback(co_await bank::payment::updateLimitConfig(req, type));
    co_return;
}