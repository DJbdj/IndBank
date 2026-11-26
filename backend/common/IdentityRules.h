#pragma once

// =====================================================================
// 身份字段校验规则（B4，需求 DI-02/03/04 + FR-AUTH-01/06）
//   用户名   4-20 位字母/数字/下划线（DI-02）
//   手机号   11 位、1[3-9] 开头（DI-03）
//   身份证   18 位、GB 11643 校验位（DI-04；末位 x 规范化为大写 X）
//   登录密码 8-20 位且同时含字母与数字（需求只要求"强度"，数值为实现校准，
//            已登记 docs/接口清单.md §6；seed 凭据满足该规则）
//   交易密码 6 位数字（FR-AUTH-06）
// =====================================================================

#include <cctype>
#include <string>
#include <string_view>

namespace bank::identity {

inline bool isValidUsername(std::string_view s)
{
    if (s.size() < 4 || s.size() > 20) return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_';
        if (!ok) return false;
    }
    return true;
}

inline bool isValidPhone(std::string_view s)
{
    if (s.size() != 11) return false;
    if (s[0] != '1' || s[1] < '3' || s[1] > '9') return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

// 规范化：去首尾空白、末位 x → X（盲索引口径，报告 8.3）
inline std::string normalizeIdCard(std::string_view s)
{
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    std::string out(s.substr(b, e - b));
    if (!out.empty() && out.back() == 'x') out.back() = 'X';
    return out;
}

// GB 11643 校验位：前 17 位加权求和 mod 11 映射 "10X98765432"
inline bool isValidIdCard18(std::string_view s)
{
    if (s.size() != 18) return false;
    static const int kWeight[17] = {7, 9, 10, 5, 8, 4, 2, 1, 6, 3, 7, 9, 10, 5, 8, 4, 2};
    static const char kCheck[11] = {'1', '0', 'X', '9', '8', '7', '6', '5', '4', '3', '2'};
    int sum = 0;
    for (int i = 0; i < 17; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        sum += (s[i] - '0') * kWeight[i];
    }
    const char last = s[17];
    if (last != kCheck[sum % 11]) return false;
    return true;
}

inline bool isValidEmail(std::string_view s)
{
    if (s.empty() || s.size() > 64) return false;
    const auto at = s.find('@');
    if (at == std::string_view::npos || at == 0 || at + 1 == s.size()) return false;
    const auto dot = s.find('.', at);
    if (dot == std::string_view::npos || dot + 1 == s.size()) return false;
    for (char c : s)
        if (c <= ' ' || c == '"' || c == '\'' || c == ',' || c == ';' || c == '\\')
            return false;
    return true;
}

// 登录密码强度：8-20 位，含字母且含数字
inline bool isStrongPassword(std::string_view s)
{
    if (s.size() < 8 || s.size() > 20) return false;
    bool hasLetter = false, hasDigit = false;
    for (char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')) hasLetter = true;
        else if (c >= '0' && c <= '9') hasDigit = true;
        else if (c < '!' || c > '~') return false;  // 仅可见 ASCII
    }
    return hasLetter && hasDigit;
}

inline bool isValidTradePassword(std::string_view s)
{
    if (s.size() != 6) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

}  // namespace bank::identity