#include <drogon/drogon.h>

#include "services/BatchService.h"

/**
 * 业务日批处理（接口清单 §3.13，CP2 杠杆组件）。
 * GET  /admin/batch-jobs               任务列表
 * POST /admin/batch-jobs/{type}/run    指定业务日期触发（防重复执行）
 * GET  /admin/batch-jobs/{id}/logs     执行明细
 */
class BatchController : public drogon::HttpController<BatchController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(BatchController::list, "/api/v1/admin/batch-jobs", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(BatchController::run, "/api/v1/admin/batch-jobs/{type}/run", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(BatchController::logs, "/api/v1/admin/batch-jobs/{id}/logs", drogon::Get, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> list(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> run(const drogon::HttpRequestPtr req,
                       std::function<void(const drogon::HttpResponsePtr&)> callback,
                       std::string type);
    drogon::Task<> logs(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback,
                        std::string id);
};

drogon::Task<> BatchController::list(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::batch::listJobs(req));
    co_return;
}

drogon::Task<> BatchController::run(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string type)
{
    callback(co_await bank::batch::runJob(req, type));
    co_return;
}

drogon::Task<> BatchController::logs(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::batch::jobLogs(req, id));
    co_return;
}