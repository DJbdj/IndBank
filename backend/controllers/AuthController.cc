#include <drogon/drogon.h>

#include "services/AuthService.h"

/**
 * 认证入口（接口清单 §3.1）。
 *   POST /api/v1/auth/register        注册（白名单 + IP 限流；B4）
 *   POST /api/v1/auth/login           用户登录（白名单 + IP 限流；B3）
 *   POST /api/v1/admin/auth/login     管理员独立入口（DF-27；B3）
 *   POST /api/v1/auth/logout          退出（AuthFilter；B3）
 *   PUT  /api/v1/auth/password        修改登录密码（AuthFilter；B4，撤销全部会话）
 *   PUT  /api/v1/auth/trade-password  交易密码设置/修改（AuthFilter；B4）
 * 用户名维度限流在 AuthService 内叠加（报告 8.1.4）。
 */
class AuthController : public drogon::HttpController<AuthController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(AuthController::registerUser, "/api/v1/auth/register", drogon::Post, "RateLimitFilter");
    ADD_METHOD_TO(AuthController::login,      "/api/v1/auth/login",       drogon::Post, "RateLimitFilter");
    ADD_METHOD_TO(AuthController::verifyLogin, "/api/v1/auth/login/verify", drogon::Post, "RateLimitFilter");
    ADD_METHOD_TO(AuthController::adminLogin, "/api/v1/admin/auth/login", drogon::Post, "RateLimitFilter");
    ADD_METHOD_TO(AuthController::adminVerifyLogin, "/api/v1/admin/auth/login/verify", drogon::Post, "RateLimitFilter");
    ADD_METHOD_TO(AuthController::logout,     "/api/v1/auth/logout",      drogon::Post, "AuthFilter");
    ADD_METHOD_TO(AuthController::changePassword, "/api/v1/auth/password", drogon::Put, "AuthFilter");
    ADD_METHOD_TO(AuthController::changeTradePassword, "/api/v1/auth/trade-password", drogon::Put, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> registerUser(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> login(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> verifyLogin(const drogon::HttpRequestPtr req,
                               std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminLogin(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminVerifyLogin(const drogon::HttpRequestPtr req,
                                    std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> logout(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> changePassword(const drogon::HttpRequestPtr req,
                                  std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> changeTradePassword(const drogon::HttpRequestPtr req,
                                       std::function<void(const drogon::HttpResponsePtr&)> callback);
};

drogon::Task<> AuthController::registerUser(const drogon::HttpRequestPtr req,
                                            std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::registerUser(req));
    co_return;
}

drogon::Task<> AuthController::login(const drogon::HttpRequestPtr req,
                                     std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::login(req, "USER"));
    co_return;
}

drogon::Task<> AuthController::verifyLogin(const drogon::HttpRequestPtr req,
                                           std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::verifyLoginChallenge(req, "USER"));
    co_return;
}

drogon::Task<> AuthController::adminLogin(const drogon::HttpRequestPtr req,
                                          std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::login(req, "ADMIN"));
    co_return;
}

drogon::Task<> AuthController::adminVerifyLogin(const drogon::HttpRequestPtr req,
                                                std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::verifyLoginChallenge(req, "ADMIN"));
    co_return;
}

drogon::Task<> AuthController::logout(const drogon::HttpRequestPtr req,
                                      std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::logout(req));
    co_return;
}

drogon::Task<> AuthController::changePassword(const drogon::HttpRequestPtr req,
                                              std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::changeLoginPassword(req));
    co_return;
}

drogon::Task<> AuthController::changeTradePassword(const drogon::HttpRequestPtr req,
                                                   std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::auth::changeTradePassword(req));
    co_return;
}