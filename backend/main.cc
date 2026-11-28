#include <drogon/drogon.h>

#include <filesystem>
#include <iostream>
#include <string>

#include "common/ApiResponse.h"
#include "services/FieldCrypto.h"
#include "services/FxService.h"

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

    // D2（报告 8.3）：字段加密密钥缺失即拒绝启动，避免空密钥/默认密钥运行。
    // 密钥经环境变量注入（run-backend.sh 从 ~/.config/indbank/keys.env 加载）。
    if (!bank::field::keysAvailable()) {
        std::cerr << "\n[FATAL] 缺少字段加密密钥环境变量 INDBANK_IDCARD_KEY / INDBANK_BIDX_KEY\n"
                  << "        （须为 64 位 hex = 32 字节）。生成方式：\n"
                  << "          mkdir -p ~/.config/indbank\n"
                  << "          printf 'INDBANK_IDCARD_KEY=%s\\nINDBANK_BIDX_KEY=%s\\n' \\\n"
                  << "            \"$(openssl rand -hex 32)\" \"$(openssl rand -hex 32)\" \\\n"
                  << "            > ~/.config/indbank/keys.env\n"
                  << "        密钥不入版本库；run-backend.sh 会自动加载该文件。\n\n";
        return 1;
    }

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

    // CP6：中行牌价采集调度（事务外 HTTP，10.7）；
    // 加密源在运行环境不可达（实测），走管理员手动发布兜底，不调度。
    bank::fx::startScheduler();

    drogon::app().run();
    return 0;
}
