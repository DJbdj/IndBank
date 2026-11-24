#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "services/AuthService.h"

/**
 * 认证过滤器（报告 8.1 校验链第 1 道，B3 公共底座）。
 *
 * 白名单接口（注册/登录/公开牌价/产品说明/健康探测）不挂本过滤器；
 * 其余接口在控制器 METHOD_LIST 中声明 "AuthFilter"。
 *
 * 职责：
 *   1. 写方法 CSRF Origin 白名单（报告 8.7，与 SameSite=Lax 叠加）
 *   2. 按路径前缀选 Cookie（/api/v1/admin/* → indbank_admin_sid，
 *      其余 → indbank_sid），校验会话（空闲/绝对超时/撤销/账号状态）
 *   3. 会话身份注入请求属性：userId / roleCode / endpoint / requestId 等，
 *      后续控制器与服务层【只从属性取 userId】，绝不信任前端传入。
 *
 * 数据归属校验不在过滤器做（资源级判定统一落服务层，报告 8.1 第 3 道）。
 */
class AuthFilter : public drogon::HttpCoroFilter<AuthFilter>
{
public:
    drogon::Task<drogon::HttpResponsePtr> doFilter(const drogon::HttpRequestPtr& req) override;
};

drogon::Task<drogon::HttpResponsePtr> AuthFilter::doFilter(const drogon::HttpRequestPtr& req)
{
    try {
        const auto method = req->method();
        if (method != drogon::Get && method != drogon::Head && method != drogon::Options) {
            if (!bank::auth::originAllowed(req))
                co_return bank::failAuto(bank::err::kForbidden, "不允许的跨域请求");
        }

        const bool adminPath = req->path().rfind("/api/v1/admin", 0) == 0;
        const std::string endpoint = adminPath ? "ADMIN" : "USER";
        const std::string token = req->getCookie(
            adminPath ? bank::auth::kAdminCookie : bank::auth::kUserCookie);
        if (token.empty())
            co_return bank::failAuto(bank::err::kUnauthorized, "未登录或会话已过期，请重新登录");

        auto sess = co_await bank::auth::validateSession(token, endpoint);
        if (!sess)
            co_return bank::failAuto(bank::err::kUnauthorized, "未登录或会话已过期，请重新登录");

        auto attrs = req->attributes();
        attrs->insert("userId", sess->userId);
        attrs->insert("userPublicId", sess->userPublicId);
        attrs->insert("username", sess->username);
        attrs->insert("roleCode", sess->roleCode);
        attrs->insert("endpoint", sess->endpoint);
        attrs->insert("sessionId", sess->sessionId);
        attrs->insert("sessionPublicId", sess->sessionPublicId);
        attrs->insert("requestId", bank::crypto::uuidV4());
        co_return nullptr;  // 放行
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "auth filter db error: " << e.base().what();
        co_return bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试");
    }
    catch (const std::exception& e) {
        LOG_ERROR << "auth filter error: " << e.what();
        co_return bank::failAuto(bank::err::kInternalError, "服务器内部错误");
    }
}