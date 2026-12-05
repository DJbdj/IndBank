#pragma once

// =====================================================================
// 加密货币（CP7 / C5，接口清单 §3.11 / §3.13）
//   GET  /crypto/prices           行情（USD + CNY 参考，30min TTL 过期标识）
//   POST /crypto/orders           模拟买卖（幂等●；同事务资金+持仓；
//                                 移动加权成本；卖出已实现收益 BR-CR-04）
//   GET  /crypto/positions        持仓（数量/成本/市值/已实现/浮动）
//   GET  /crypto/orders           订单（价格快照）
//   GET  /crypto/wallets          演示钱包（公开地址，非充值入口 BR-CR-05）
//   CP11 扩展：
//   GET  /crypto/networks         交易链字典（订单选链/钱包按链匹配）
//   GET  /crypto/klines           K线 OHLC（Windows 侧 OKX 采集写入，只读）
//   GET/POST/PUT /crypto/my-wallets  用户自有钱包（添加/修改走 WALLET_CHANGE 审核）
//   GET  /crypto/my-wallet-applications  本人钱包申请记录
//   管理端：资产启停 / 手动发布备用价 / 地址管理 / 链字典维护
// 运行环境实测 CoinGecko/OKX 不可达 → 手动发布兜底（预研三级降级最后一级）。
// 数量 DECIMAL(36,18) 有效 8 位；价格快照 CNY 参考价（中行折算价换算可追溯）。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::cryptoasset {

drogon::Task<drogon::HttpResponsePtr> prices(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> order(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> positions(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> listOrders(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> wallets(const drogon::HttpRequestPtr& req);

// ---- CP11：链字典 / K线 / 用户钱包 ----
drogon::Task<drogon::HttpResponsePtr> networks(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> klines(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> myWallets(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> addMyWallet(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> changeMyWallet(const drogon::HttpRequestPtr& req,
                                                     const std::string& walletPublicId);
drogon::Task<drogon::HttpResponsePtr> myWalletApplications(const drogon::HttpRequestPtr& req);

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminAssets(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateAsset(const drogon::HttpRequestPtr& req,
                                                  const std::string& assetCode);
drogon::Task<drogon::HttpResponsePtr> publishPrice(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> adminWallets(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createWallet(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateWallet(const drogon::HttpRequestPtr& req,
                                                   const std::string& addressId);
drogon::Task<drogon::HttpResponsePtr> adminNetworks(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createNetwork(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateNetwork(const drogon::HttpRequestPtr& req,
                                                    const std::string& networkId);

}  // namespace bank::cryptoasset