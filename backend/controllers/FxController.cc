#include <drogon/drogon.h>

#include "services/FxService.h"

/**
 * 外汇兑换（接口清单 §3.10 / §3.13，CP6/C4）。
 * GET  /fx/rates            牌价（最新 active 批次 + 过期标识）
 * POST /fx/quotes           报价（60s）
 * POST /fx/orders           成交（幂等●）
 * GET  /fx/orders           兑换记录
 * 管理端：/admin/fx/rates 批次 / 手动发布 / 波动确认 / 采集触发 / 数据源
 */
class FxController : public drogon::HttpController<FxController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(FxController::rates, "/api/v1/fx/rates", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(FxController::quote, "/api/v1/fx/quotes", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(FxController::order, "/api/v1/fx/orders", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(FxController::orders, "/api/v1/fx/orders", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(FxController::adminRates, "/api/v1/admin/fx/rates", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(FxController::publishManual, "/api/v1/admin/fx/rates", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(FxController::confirm, "/api/v1/admin/fx/rates/{batch}/confirm", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(FxController::collect, "/api/v1/admin/fx/collect", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(FxController::sources, "/api/v1/admin/market-sources", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(FxController::updateSource, "/api/v1/admin/market-sources/{id}", drogon::Put, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> rates(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> quote(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> order(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> orders(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminRates(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> publishManual(const drogon::HttpRequestPtr req,
                                 std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> confirm(const drogon::HttpRequestPtr req,
                           std::function<void(const drogon::HttpResponsePtr&)> callback,
                           std::string batch);
    drogon::Task<> collect(const drogon::HttpRequestPtr req,
                           std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> sources(const drogon::HttpRequestPtr req,
                           std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateSource(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback,
                                std::string id);
};

drogon::Task<> FxController::rates(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::rates(req));
    co_return;
}

drogon::Task<> FxController::quote(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::quote(req));
    co_return;
}

drogon::Task<> FxController::order(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::order(req));
    co_return;
}

drogon::Task<> FxController::orders(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::listOrders(req));
    co_return;
}

drogon::Task<> FxController::adminRates(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::adminRates(req));
    co_return;
}

drogon::Task<> FxController::publishManual(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::publishManual(req));
    co_return;
}

drogon::Task<> FxController::confirm(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string batch)
{
    callback(co_await bank::fx::confirmBatch(req, batch));
    co_return;
}

drogon::Task<> FxController::collect(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::collectNow(req));
    co_return;
}

drogon::Task<> FxController::sources(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::fx::adminSources(req));
    co_return;
}

drogon::Task<> FxController::updateSource(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::fx::updateSource(req, id));
    co_return;
}