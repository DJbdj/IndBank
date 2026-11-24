#include <drogon/drogon.h>

#include "services/AuthService.h"

/**
 * 认证入口（接口清单 §3.1，B3 最小闭环）。
 *   POST /api/v1/auth/login        用户登录（白名单，无过滤器）
 *   POST /api/v1/admin/auth/login  管理员独立入口（DF-27 双端隔离）
 *   POST /api/v1/auth/logout       退出（AuthFilter）
 * 注册/改密/交易密码在 B4 扩展，路由与错误码届时同步接口清单。
 */
class AuthController : public drogon::HttpController<AuthController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AuthController::login,      "/api/v1/auth/login",       drogon::Post);
    ADD_METHOD_TO(AuthController::adminLogin, "/api/v1/admin/auth/login", drogon::Post);
    ADD_METHOD_TO(AuthController::logout,     "/api/v1/auth/logout",      drogon::Post, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> login(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminLogin(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> logout(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
};

drogon::Task<> AuthController::login(const drogon::HttpRequestPtr req,
                                     std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::login(req, "USER"));
    co_return;
}

drogon::Task<> AuthController::adminLogin(const drogon::HttpRequestPtr req,
                                          std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::login(req, "ADMIN"));
    co_return;
}

drogon::Task<> AuthController::logout(const drogon::HttpRequestPtr req,
                                      std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::logout(req));
    co_return;
}