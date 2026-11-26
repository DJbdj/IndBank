#pragma once

// =====================================================================
// 滑动窗口限流（B4，报告 8.1.4 / NFR-SEC-05）
// 维度：IP+接口（RateLimitFilter）与 用户名+接口（登录/注册服务层）。
// 窗口与阈值外部化于 config.json custom_config.rate_limit：
//   { "window_seconds": 60, "login_max": 10, "register_max": 5 }
// 进程内存实现（单实例部署形态）；超限返回 42901 / HTTP 429。
// =====================================================================

#include <chrono>
#include <deque>
#include <map>
#include <mutex>
#include <string>

namespace bank {

class RateLimiter {
public:
    static RateLimiter& instance()
    {
        static RateLimiter r;
        return r;
    }

    // 窗口内命中数 < maxHits 才放行；顺带清理过期戳
    bool allow(const std::string& key, int maxHits, int windowSeconds)
    {
        const auto now = std::chrono::steady_clock::now();
        const auto window = std::chrono::seconds(windowSeconds);
        std::lock_guard<std::mutex> lock(mutex_);
        auto& q = hits_[key];
        while (!q.empty() && now - q.front() > window) q.pop_front();
        if (static_cast<int>(q.size()) >= maxHits) return false;
        q.push_back(now);
        // 防内存膨胀：键过多时清掉空队列
        if (hits_.size() > 4096) {
            for (auto it = hits_.begin(); it != hits_.end();) {
                if (it->second.empty()) it = hits_.erase(it);
                else ++it;
            }
        }
        return true;
    }

private:
    std::mutex mutex_;
    std::map<std::string, std::deque<std::chrono::steady_clock::time_point>> hits_;
};

}  // namespace bank