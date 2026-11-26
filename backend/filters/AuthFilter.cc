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
 *   2. 按路径前缀选 Cookie（/api/v1/admin/ 前缀 → indbank_admin_sid，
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
        std::string endpoint = adminPath ? "ADMIN" : "USER";
        std::string token = req->getCookie(
            adminPath ? bank::auth::kAdminCookie : bank::auth::kUserCookie);
        // 报告 8.1：普通用户令牌访问管理端返回 40301（而非 401）。
        // 双端 Cookie 隔离下用户 Cookie 不会自动发往管理端路径；
        // 若显式携带用户 Cookie 而无管理端 Cookie，按 USER 端校验后交 AdminFilter 拒绝。
        if (adminPath && token.empty()) {
            const std::string userToken = req->getCookie(bank::auth::kUserCookie);
            if (!userToken.empty()) {
                token = userToken;
                endpoint = "USER";
            }
        }
        // /profile 兼作双端会话恢复探针：管理端刷新时无用户 Cookie，
        // 回退管理端 Cookie 校验本人资料（仅限本路径，其余用户侧接口仍要求 USER 会话）
        if (!adminPath && token.empty() && req->path() == "/api/v1/profile") {
            const std::string adminToken = req->getCookie(bank::auth::kAdminCookie);
            if (!adminToken.empty()) {
                token = adminToken;
                endpoint = "ADMIN";
            }
        }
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

        // 首登/重置后强制改密（表 7-12 / FR-AUTH-10）：仅放行改密/退出/查看资料
        if (sess->mustChangePassword) {
            const std::string p = req->path();
            const auto m = req->method();
            const bool allowed =
                (p == "/api/v1/auth/password" && m == drogon::Put) ||
                (p == "/api/v1/auth/logout" && m == drogon::Post) ||
                (p == "/api/v1/profile" && m == drogon::Get);
            if (!allowed)
                co_return bank::failAuto(bank::err::kStatusInvalid,
                                         "请先修改初始密码后再进行其他操作");
        }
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