#include <drogon/drogon.h>

#include "services/StatsService.h"

/**
 * 基础统计（接口清单 §3.12 / §3.13，CP5/B8a）。
 * GET /stats/transactions | /stats/investment | /stats/credit-card   本人聚合
 * GET /admin/stats                                                   全行概览
 */
class StatsController : public drogon::HttpController<StatsController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(StatsController::transactions, "/api/v1/stats/transactions", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(StatsController::investment, "/api/v1/stats/investment", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(StatsController::creditCard, "/api/v1/stats/credit-card", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(StatsController::adminStats, "/api/v1/admin/stats", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(StatsController::assets, "/api/v1/stats/assets", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(StatsController::fx, "/api/v1/stats/fx", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(StatsController::crypto, "/api/v1/stats/crypto", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(StatsController::config, "/api/v1/admin/system-config", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(StatsController::updateConfig, "/api/v1/admin/system-config/{key}", drogon::Put, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> transactions(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> investment(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> creditCard(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminStats(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> assets(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> fx(const drogon::HttpRequestPtr req,
                      std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> crypto(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> config(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateConfig(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback,
                                std::string key);
};

drogon::Task<> StatsController::assets(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::assetStats(req));
    co_return;
}

drogon::Task<> StatsController::fx(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::fxStats(req));
    co_return;
}

drogon::Task<> StatsController::crypto(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::cryptoStats(req));
    co_return;
}

drogon::Task<> StatsController::config(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::systemConfig(req));
    co_return;
}

drogon::Task<> StatsController::updateConfig(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string key)
{
    callback(co_await bank::stats::updateConfig(req, key));
    co_return;
}

drogon::Task<> StatsController::transactions(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::transactionStats(req));
    co_return;
}

drogon::Task<> StatsController::investment(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::investmentStats(req));
    co_return;
}

drogon::Task<> StatsController::creditCard(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::creditCardStats(req));
    co_return;
}

drogon::Task<> StatsController::adminStats(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::stats::adminStats(req));
    co_return;
}