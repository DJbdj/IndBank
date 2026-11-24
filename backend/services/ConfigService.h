#pragma once

// =====================================================================
// 系统参数服务（system_config，表 7-11 的 13+1 项）
// 懒加载 + 60 秒缓存；参数是低频变更数据，缓存窗口内的旧值可接受。
// 键名与 seed.sql 完全一致：session_idle_timeout / session_absolute_ttl /
// login_fail_threshold / login_lock_duration / idempotency_ttl / page_size ...
// =====================================================================

#include <drogon/drogon.h>

#include <cstdint>
#include <map>
#include <string>

namespace bank {

class ConfigService {
public:
    static ConfigService& instance();

    // 整数参数；缺失/非法时用 fallback（并记 WARN 日志）
    drogon::Task<int> getInt(const std::string& key, int fallback);
    drogon::Task<std::string> getString(const std::string& key,
                                        const std::string& fallback);

private:
    ConfigService() = default;
    drogon::Task<> ensureLoaded();

    drogon::Mutex mutex_;
    std::map<std::string, std::string> cache_;
    std::chrono::steady_clock::time_point loadedAt_{};
    bool loaded_ = false;
};

}  // namespace bank