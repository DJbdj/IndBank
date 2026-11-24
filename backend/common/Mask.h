#pragma once

// =====================================================================
// 序列化层统一脱敏（报告 8.5 表 8-9；AGENTS §6）
// 规则与前端 frontend/src/utils/mask.ts 同源，两端不得各自拼接掩码。
//   银行卡号/账号  6222 **** **** 1234（前 4 后 4，中间按 4 位分组打星）
//   手机号         138****5678
//   姓名           张* / 张**（保留首字符，其余按字符打星）
//   身份证号       前 6 位 + ******** + 后 4 位
// 完整值只能经专用 reveal 接口（交易密码/重新认证 + 审计）返回，
// 默认列表与详情接口永不返回完整值。
// =====================================================================

#include <string>
#include <string_view>

namespace bank::mask {

namespace detail {

// 取 UTF-8 首字符的字节长度（姓名脱敏按"字符"而非字节）
inline size_t utf8CharLen(unsigned char lead)
{
    if (lead < 0x80) return 1;
    if ((lead >> 5) == 0x06) return 2;
    if ((lead >> 4) == 0x0E) return 3;
    if ((lead >> 3) == 0x1E) return 4;
    return 1;
}

// 统计 UTF-8 字符数
inline size_t utf8Len(std::string_view s)
{
    size_t n = 0, i = 0;
    while (i < s.size()) {
        i += utf8CharLen(static_cast<unsigned char>(s[i]));
        ++n;
    }
    return n;
}

}  // namespace detail

// 卡号/账号：前 4 后 4 保留，中间每 4 位一组 "****"。
// 长度不足 8 时全部打星（防短值泄露）。
inline std::string cardNo(std::string_view no)
{
    if (no.size() < 8) return std::string(no.size(), '*');
    std::string out(no.substr(0, 4));
    const size_t mid = no.size() - 8;
    for (size_t i = 0; i < mid; i += 4) {
        out += " ****";
    }
    out += " ";
    out += no.substr(no.size() - 4);
    return out;
}

// 手机号：138****5678（非 11 位时保守全打星留后 4）
inline std::string phone(std::string_view p)
{
    if (p.size() != 11) {
        if (p.size() <= 4) return std::string(p.size(), '*');
        return std::string(p.size() - 4, '*') + std::string(p.substr(p.size() - 4));
    }
    return std::string(p.substr(0, 3)) + "****" + std::string(p.substr(7));
}

// 姓名：保留首字符，其余每字符一个 *（张* / 张** / 欧阳**）
inline std::string name(std::string_view n)
{
    if (n.empty()) return "";
    const size_t firstLen = detail::utf8CharLen(static_cast<unsigned char>(n[0]));
    const size_t chars = detail::utf8Len(n);
    return std::string(n.substr(0, firstLen)) + std::string(chars > 0 ? chars - 1 : 0, '*');
}

// 身份证号：前 6 + ******** + 后 4（仅本人按需展示；日志不记录）
inline std::string idCard(std::string_view id)
{
    if (id.size() < 11) return std::string(id.size(), '*');
    return std::string(id.substr(0, 6)) + "********" + std::string(id.substr(id.size() - 4));
}

}  // namespace bank::mask