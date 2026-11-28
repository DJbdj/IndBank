#pragma once

// =====================================================================
// 加密货币（CP7 / C5，接口清单 §3.11 / §3.13）
//   GET  /crypto/prices           行情（USD + CNY 参考，30min TTL 过期标识）
//   POST /crypto/orders           模拟买卖（幂等●；同事务资金+持仓；
//                                 移动加权成本；卖出已实现收益 BR-CR-04）
//   GET  /crypto/positions        持仓（数量/成本/市值/已实现/浮动）
//   GET  /crypto/orders           订单（价格快照）
//   GET  /crypto/wallets          演示钱包（公开地址，非充值入口 BR-CR-05）
//   管理端：资产启停 / 手动发布备用价 / 地址管理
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

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminAssets(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateAsset(const drogon::HttpRequestPtr& req,
                                                  const std::string& assetCode);
drogon::Task<drogon::HttpResponsePtr> publishPrice(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> adminWallets(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createWallet(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateWallet(const drogon::HttpRequestPtr& req,
                                                   const std::string& addressId);

}  // namespace bank::cryptoasset