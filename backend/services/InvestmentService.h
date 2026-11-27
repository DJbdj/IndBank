#pragma once

// =====================================================================
// 理财与基金（CP3 / C2，接口清单 §3.7 / §3.8 / §3.13）
// 理财：GET /wealth-products、POST /wealth-orders（幂等）、GET /wealth-positions、
//       POST /wealth-orders/{id}/redeem（到期赎回，幂等）、GET /wealth-income
//       到期批量走 CP2 框架 sp_settle_wealth_maturity；本服务做手工到期赎回。
// 基金：GET /funds、GET /funds/{id}/nav、POST /fund-orders（申购/赎回，幂等）、
//       GET /fund-positions、GET /fund-orders
//       T+0 模拟即时确认（BR-FUND-05）；净值快照历史不变（BR-FUND-03）；
//       移动加权平均成本；浮动/已实现收益分列（BR-FUND-04）。
// 金额/净值/份额一律 Decimal 字符串，运算全部 SQL DECIMAL（AGENTS §4）。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::invest {

// ---- 理财 ----
drogon::Task<drogon::HttpResponsePtr> listWealthProducts(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> buyWealth(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> wealthPositions(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> redeemWealth(const drogon::HttpRequestPtr& req,
                                                   const std::string& orderPublicId);
drogon::Task<drogon::HttpResponsePtr> wealthIncome(const drogon::HttpRequestPtr& req);

// ---- 基金 ----
drogon::Task<drogon::HttpResponsePtr> listFunds(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> fundNav(const drogon::HttpRequestPtr& req,
                                              const std::string& fundCode);
drogon::Task<drogon::HttpResponsePtr> fundOrder(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> fundPositions(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> fundOrders(const drogon::HttpRequestPtr& req);

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminWealthProducts(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createWealthProduct(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateWealthProduct(const drogon::HttpRequestPtr& req,
                                                          const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> adminFunds(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createFund(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateFund(const drogon::HttpRequestPtr& req,
                                                 const std::string& fundCode);
drogon::Task<drogon::HttpResponsePtr> publishNav(const drogon::HttpRequestPtr& req,
                                                 const std::string& fundCode);

}  // namespace bank::invest