#include <drogon/HttpController.h>
#include <drogon/orm/DbClient.h>
#include <drogon/utils/coroutine.h>

#include "common/ApiResponse.h"

using namespace drogon;
using namespace drogon::orm;

/**
 * B0 环境自检接口。
 *   GET /api/health/ping  —— 不碰数据库，验证 浏览器 → Vite 代理 → Drogon
 *   GET /api/health/db    —— 执行 SELECT 1，验证 Drogon → MariaDB
 *
 * 这是 B0 的核心交付物："打通一条前端 → 后端 → MariaDB 的 select 1"。
 *
 * CP10 权限收紧：环境自检仅管理端可见。两个探针挂 AuthFilter+AdminFilter
 * （多过滤器必须独立字符串参数，B4 实测坑）；/api/health 非 /api/v1/admin
 * 前缀，AuthFilter 内对该前缀特判选管理端 Cookie。dev-frontend.ps1 的
 * 无凭据启动探针改用 40101 判活（服务在线即可达，鉴权拒绝≠不可达）。
 */
class HealthController : public drogon::HttpController<HealthController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(HealthController::ping,    "/api/health/ping", Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(HealthController::dbProbe, "/api/health/db",   Get, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    void ping(const HttpRequestPtr& req,
              std::function<void(const HttpResponsePtr&)>&& callback);

    // 协程处理器：返回类型必须是 Task<>，
    // 否则编译报 "unable to find the promise type for this coroutine"
    Task<> dbProbe(const HttpRequestPtr req,
                   std::function<void(const HttpResponsePtr&)> callback);
};

void HealthController::ping(const HttpRequestPtr& /*req*/,
                            std::function<void(const HttpResponsePtr&)>&& callback)
{
    Json::Value data;
    data["pong"]    = true;
    data["service"] = "indbank-api";
    callback(bank::ok(data));
}

Task<> HealthController::dbProbe(const HttpRequestPtr /*req*/,
                                 std::function<void(const HttpResponsePtr&)> callback)
{
    auto db = app().getDbClient("bank");

    try {
        auto result = co_await db->execSqlCoro(
            "SELECT 1 AS ok, VERSION() AS ver, DATABASE() AS db, NOW() AS ts");

        if (result.empty()) {
            callback(bank::fail(bank::err::kDbError, "数据库无返回结果"));
            co_return;
        }

        const auto& row = result[0];
        Json::Value data;
        data["ok"]  = row["ok"].as<int>();
        data["ver"] = row["ver"].isNull() ? "" : row["ver"].as<std::string>();
        data["db"]  = row["db"].isNull()  ? "" : row["db"].as<std::string>();
        data["ts"]  = row["ts"].isNull()  ? "" : row["ts"].as<std::string>();

        callback(bank::ok(data));
    }
    catch (const DrogonDbException& e) {
        // 组件验收表第 9 项：错误详情只写服务端日志，
        // 绝不向页面返回 SQL、密码或内部堆栈。
        LOG_ERROR << "db probe failed: " << e.base().what();
        callback(bank::fail(bank::err::kDbError, "数据库暂时不可用，请稍后重试"));
    }
    catch (const std::exception& e) {
        LOG_FATAL << "unexpected error in dbProbe: " << e.what();
        callback(bank::fail(bank::err::kInternalError, "服务器内部错误"));
    }
}
