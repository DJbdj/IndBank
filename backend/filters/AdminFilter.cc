#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "services/AuditService.h"
#include "services/AuthService.h"

/**
 * 管理端角色过滤器（报告 8.1 校验链第 2 道）。
 * 挂在 AuthFilter 之后（"AuthFilter,AdminFilter"）：
 * 会话端别与角色都必须是 ADMIN；普通用户令牌访问管理端 → 40301 + 审计。
 * 前端隐藏菜单只是 UX，本过滤器才是权限控制（AGENTS §6）。
 */
class AdminFilter : public drogon::HttpCoroFilter<AdminFilter>
{
public:
    drogon::Task<drogon::HttpResponsePtr> doFilter(const drogon::HttpRequestPtr& req) override;
};

drogon::Task<drogon::HttpResponsePtr> AdminFilter::doFilter(const drogon::HttpRequestPtr& req)
{
    const auto attrs = req->attributes();
    const bool isAdmin = attrs->find("endpoint") &&
                         attrs->get<std::string>("endpoint") == "ADMIN" &&
                         attrs->get<std::string>("roleCode") == "ADMIN";
    if (isAdmin)
        co_return nullptr;

    // 越权访问必须留痕（BR-GEN-06 / 报告 8.1 第 4 道）
    bank::audit::Entry e;
    e.operatorId   = attrs->find("userId") ? attrs->get<int64_t>("userId") : 0;
    e.operatorRole = attrs->find("endpoint") ? attrs->get<std::string>("endpoint") : "";
    e.actionType   = "FORBIDDEN";
    e.objectType   = "API";
    e.objectId     = req->path();
    e.requestId    = attrs->find("requestId") ? attrs->get<std::string>("requestId") : "";
    e.ipAddress    = bank::auth::clientIp(req);
    e.result       = "FAILED";
    try {
        co_await bank::audit::writeStandalone(e);
    }
    catch (const std::exception& ex) {
        LOG_ERROR << "forbidden audit failed: " << ex.what();
    }
    co_return bank::failAuto(bank::err::kForbidden, "无权访问管理端接口");
}