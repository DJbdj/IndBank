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
    METHOD_LIST_END

    drogon::Task<> transactions(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> investment(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> creditCard(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminStats(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
};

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