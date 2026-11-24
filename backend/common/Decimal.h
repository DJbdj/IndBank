#pragma once

// =====================================================================
// 十进制金额字符串校验（B3 公共底座，AGENTS §4 / 需求 §7.5）
// 金额在接口与状态中一律十进制字符串；本头文件只做【字符串形态校验】，
// 不做任何算术运算 —— 运算全部交给后端 SQL / MariaDB DECIMAL。
// 禁止把字符串转 double 再判断（浮点误差会放行非法精度）。
// =====================================================================

#include <string_view>

namespace bank::decimal {

// 校验十进制字符串形态：
//   - 可选负号（allowNegative）
//   - 整数部分 1..intDigits 位（禁止前导零，"0" 除外）
//   - 小数部分 0..scale 位
//   - 禁止指数、空白、正号、空串
// 例：isValid("1234.56", 16, 2) = true；isValid("1234.567", 16, 2) = false
inline bool isValid(std::string_view s,
                    unsigned intDigits,
                    unsigned scale,
                    bool allowNegative = false)
{
    if (s.empty()) return false;
    size_t i = 0;
    if (s[0] == '-') {
        if (!allowNegative) return false;
        i = 1;
        if (i == s.size()) return false;
    }
    const size_t intStart = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    const size_t intLen = i - intStart;
    if (intLen == 0 || intLen > intDigits) return false;
    if (intLen > 1 && s[intStart] == '0') return false;  // 前导零
    if (i == s.size()) return true;
    if (s[i] != '.') return false;
    ++i;
    const size_t fracStart = i;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9') ++i;
    const size_t fracLen = i - fracStart;
    if (fracLen == 0 || fracLen > scale) return false;
    return i == s.size();
}

// 是否为全零（"0" / "0.00" / "-0.000"）
inline bool isZero(std::string_view s)
{
    for (char c : s) {
        if (c >= '1' && c <= '9') return false;
    }
    return true;
}

// 资金金额（DECIMAL(18,2)）：> 0、最多 16 位整数 + 2 位小数
inline bool isPositiveAmount(std::string_view s)
{
    return isValid(s, 16, 2, /*allowNegative=*/false) && !isZero(s);
}

// 非负金额（允许 0，用于余额/冻结额等展示值回传校验）
inline bool isNonNegativeAmount(std::string_view s)
{
    return isValid(s, 16, 2, /*allowNegative=*/false);
}

}  // namespace bank::decimal