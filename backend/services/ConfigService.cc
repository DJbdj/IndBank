#include "services/ConfigService.h"

#include "db/DbUtil.h"

#include <charconv>

namespace bank {

ConfigService& ConfigService::instance()
{
    static ConfigService svc;
    return svc;
}

drogon::Task<> ConfigService::ensureLoaded()
{
    auto lock = co_await mutex_.scoped_lock();
    const auto now = std::chrono::steady_clock::now();
    if (loaded_ && now - loadedAt_ < std::chrono::seconds(60))
        co_return;

    auto rows = co_await db::bankDb()->execSqlCoro(
        "SELECT config_key, config_value FROM system_config");
    std::map<std::string, std::string> fresh;
    for (const auto& row : rows)
        fresh[row["config_key"].as<std::string>()] = row["config_value"].as<std::string>();
    cache_ = std::move(fresh);
    loaded_ = true;
    loadedAt_ = now;
}

drogon::Task<std::string> ConfigService::getString(const std::string& key,
                                                   const std::string& fallback)
{
    co_await ensureLoaded();
    auto lock = co_await mutex_.scoped_lock();
    auto it = cache_.find(key);
    co_return it == cache_.end() ? fallback : it->second;
}

drogon::Task<int> ConfigService::getInt(const std::string& key, int fallback)
{
    const std::string raw = co_await getString(key, "");
    int value = 0;
    if (!raw.empty()) {
        auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + raw.size(), value);
        if (ec == std::errc() && ptr == raw.data() + raw.size())
            co_return value;
    }
    LOG_WARN << "system_config key missing or not INT: " << key
             << ", fallback=" << fallback;
    co_return fallback;
}

}  // namespace bank