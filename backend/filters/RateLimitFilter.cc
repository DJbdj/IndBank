#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/RateLimiter.h"
#include "services/AuthService.h"

/**
 * IP+接口维度滑动窗口限流（报告 8.1.4）。
 * 挂在登录/注册路由（"RateLimitFilter"）；用户名维度在 AuthService 内叠加。
 * 阈值外部化：custom_config.rate_limit.{window_seconds,login_max,register_max}。
 */
class RateLimitFilter : public drogon::HttpCoroFilter<RateLimitFilter>
{
public:
    drogon::Task<drogon::HttpResponsePtr> doFilter(const drogon::HttpRequestPtr& req) override;
};

drogon::Task<drogon::HttpResponsePtr> RateLimitFilter::doFilter(const drogon::HttpRequestPtr& req)
{
    const auto& cfg = drogon::app().getCustomConfig()["rate_limit"];
    const int window = cfg.get("window_seconds", 60).asInt();
    const bool isRegister = req->path().find("/auth/register") != std::string::npos;
    const int maxHits = isRegister ? cfg.get("register_max", 5).asInt()
                                   : cfg.get("login_max", 10).asInt();
    const std::string key = bank::auth::clientIp(req) + "|" + req->path();
    if (!bank::RateLimiter::instance().allow(key, maxHits, window)) {
        co_return bank::failAuto(bank::err::kTooManyRequests,
                                 "操作过于频繁，请稍后再试");
    }
    co_return nullptr;
}