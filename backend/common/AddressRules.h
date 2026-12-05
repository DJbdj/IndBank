#pragma once

#include <regex>
#include <string>

namespace bank::address {

// =====================================================================
// 加密钱包公开地址格式校验（CP11；BR-CR-05 仅公开地址，无私钥）。
// 按 crypto_network.address_format 字典键分发（fail-closed：未知格式拒绝）。
// 扩展新链 = 字典加行 + 此处加一个 format 分支（如 TRON base58 复用 BTC 正则）。
// CryptoService（提交申请）与 ApprovalService（审核通过复查）共用，
// 消除两处重复实现。EIP-55 大小写强校验不做（演示口径，沿 CP7 登记）。
// =====================================================================
inline bool addressValidForFormat(const std::string& format, const std::string& addr)
{
    if (format == "BTC_BASE58_BECH32") {
        static const std::regex re(
            "^(1[1-9A-HJ-NP-Za-km-z]{25,34}|3[1-9A-HJ-NP-Za-km-z]{25,34}"
            "|bc1[02-9ac-hj-np-z]{11,71})$");
        return std::regex_match(addr, re);
    }
    if (format == "EVM_HEX") {
        static const std::regex re("^0x[0-9a-fA-F]{40}$");
        return std::regex_match(addr, re);
    }
    return false;
}

}  // namespace bank::address