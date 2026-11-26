#include <drogon/drogon.h>

#include "services/ApprovalService.h"

/**
 * 审核中心工作台（接口清单 §3.13，B5 通用审核框架）。
 * GET  /admin/approvals             待审核/全部列表（biz_type/result 筛选+分页）
 * GET  /admin/approvals/{id}        审核详情（申请数据+业务对象快照）
 * POST /admin/approvals/{id}/approve 通过（按 biz_type 分发业务动作，同事务）
 * POST /admin/approvals/{id}/reject  驳回（理由必填）
 * 重复审核拒绝（40901）；审核期间业务对象保持原状态（BR-ACC-02）。
 */
class ApprovalController : public drogon::HttpController<ApprovalController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(ApprovalController::list, "/api/v1/admin/approvals", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(ApprovalController::detail, "/api/v1/admin/approvals/{id}", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(ApprovalController::approve, "/api/v1/admin/approvals/{id}/approve", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(ApprovalController::reject, "/api/v1/admin/approvals/{id}/reject", drogon::Post, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> list(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> detail(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback,
                          std::string id);
    drogon::Task<> approve(const drogon::HttpRequestPtr req,
                           std::function<void(const drogon::HttpResponsePtr&)> callback,
                           std::string id);
    drogon::Task<> reject(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback,
                          std::string id);
};

drogon::Task<> ApprovalController::list(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::approval::list(req));
    co_return;
}

drogon::Task<> ApprovalController::detail(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::approval::detail(req, id));
    co_return;
}

drogon::Task<> ApprovalController::approve(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::approval::approve(req, id));
    co_return;
}

drogon::Task<> ApprovalController::reject(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::approval::reject(req, id));
    co_return;
}