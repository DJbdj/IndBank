#include <drogon/drogon.h>

#include <filesystem>
#include <iostream>
#include <string>

#include "common/ApiResponse.h"

/**
 * IndBank API 入口。
 *
 * 用法： indbank_api <config.json 路径>
 * 因为编译产物在 WSL ext4（~/build/indbank-backend），源码在 /mnt/e，
 * 所以配置文件路径必须显式传入，不能依赖 cwd。
 * 见 scripts/wsl/dev-backend.sh
 */
int main(int argc, char* argv[])
{
    const std::string cfgPath = (argc > 1) ? argv[1] : "config.json";

    if (!std::filesystem::exists(cfgPath)) {
        std::cerr << "\n[FATAL] 找不到配置文件: " << cfgPath << "\n"
                  << "        请执行:\n"
                  << "          cd backend && cp config.example.json config.json\n"
                  << "        然后把 db_clients[0].passwd 改成 bank_app 的真实密码\n"
                  << "        （config.json 已被 .gitignore 忽略，不会入库）\n\n";
        return 1;
    }

    drogon::app().loadConfigFile(cfgPath);

    // 全局兜底：任何逃逸到框架层的异常都不把内部信息吐给前端。
    // 组件验收表第 9 项。
    drogon::app().setExceptionHandler(
        [](const std::exception& e,
           const drogon::HttpRequestPtr& req,
           std::function<void(const drogon::HttpResponsePtr&)>&& callback) {
            LOG_FATAL << "unhandled exception on " << req->path() << " : " << e.what();
            callback(bank::fail(bank::err::kInternalError,
                                "服务器内部错误",
                                drogon::k500InternalServerError));
        });

    LOG_INFO << "==============================================";
    LOG_INFO << " IndBank API starting";
    LOG_INFO << " config = " << cfgPath;
    LOG_INFO << "==============================================";

    drogon::app().run();
    return 0;
}
