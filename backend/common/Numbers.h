#pragma once

// =====================================================================
// 业务编号取号（B5，13.2 / D4 / H1：SEQUENCE 预取号，事务内单条 INSERT）
//   申请号 APP+yyyyMMdd+8位（seq_app）
//   审核号 APV+yyyyMMdd+8位（seq_apv）
//   账户号 6222+12位序列（seq_account，DI-06 机构码+序列）
//   卡号   622202+12位序列+Luhn 校验位（seq_card，DI-07 19位）
// 序列非事务允许间隙；全局递增非按日重置（报告已注明取舍）。
// =====================================================================

#include <drogon/drogon.h>

#include <chrono>
#include <ctime>
#include <memory>
#include <string>

namespace bank::numbers {

inline std::string today8()
{
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
    localtime_r(&t, &tm);
    char buf[16];
    std::strftime(buf, sizeof(buf), "%Y%m%d", &tm);
    return std::string(buf);
}

inline std::string lpad(int64_t n, size_t width)
{
    std::string s = std::to_string(n);
    if (s.size() >= width) return s.substr(s.size() - width);
    return std::string(width - s.size(), '0') + s;
}

// 通用单号：前缀 + yyyyMMdd + LPAD(NEXT VALUE FOR seq, width)
inline drogon::Task<std::string> bizNo(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    const std::string& prefix,
    const std::string& seqName,
    size_t width)
{
    auto r = co_await tr->execSqlCoro("SELECT NEXT VALUE FOR " + seqName + " AS n");
    co_return prefix + today8() + lpad(r[0]["n"].as<int64_t>(), width);
}

inline drogon::Task<std::string> accountNo(
    const std::shared_ptr<drogon::orm::Transaction>& tr)
{
    auto r = co_await tr->execSqlCoro("SELECT NEXT VALUE FOR seq_account AS n");
    co_return "6222" + lpad(r[0]["n"].as<int64_t>(), 12);
}

// Luhn 校验位（输入 18 位数字串，返回追加校验位后的 19 位）
inline std::string luhnComplete(const std::string& eighteen)
{
    int sum = 0;
    // 从右往左（含待追加位的位权）：校验位在最右，故原 18 位从最右起为偶数位权×2
    for (size_t i = 0; i < eighteen.size(); ++i) {
        int d = eighteen[eighteen.size() - 1 - i] - '0';
        if (i % 2 == 0) {  // 距校验位 1,3,5... 位 → ×2
            d *= 2;
            if (d > 9) d -= 9;
        }
        sum += d;
    }
    const int check = (10 - (sum % 10)) % 10;
    return eighteen + std::to_string(check);
}

inline drogon::Task<std::string> cardNo(
    const std::shared_ptr<drogon::orm::Transaction>& tr)
{
    auto r = co_await tr->execSqlCoro("SELECT NEXT VALUE FOR seq_card AS n");
    co_return luhnComplete("622202" + lpad(r[0]["n"].as<int64_t>(), 12));
}

}  // namespace bank::numbers