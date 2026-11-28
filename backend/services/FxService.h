#pragma once

// =====================================================================
// 外汇兑换（CP6 / C4，接口清单 §3.10 / §3.13）
//   GET  /fx/rates                牌价查询（最新 active 批次 + 过期标识）
//   POST /fx/quotes               报价（60s，购汇 SPOT_SELL / 结汇 SPOT_BUY）
//   POST /fx/orders               成交（幂等●；快照汇率；双流水；JPY 0 位；
//                                 舍入差额；CNY 等值限额 BR-FX-08）
//   GET  /fx/orders               兑换记录（筛选/分页）
//   管理端：数据源状态 / 手动发布备用牌价 / 波动确认 / 采集触发
// 硬约束（10.7 / BR-GEN-12）：外部 HTTP 请求严禁放进资金事务；
//   采集器独立协程（事务外抓取解析 → 短事务落库）。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::fx {

drogon::Task<drogon::HttpResponsePtr> rates(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> quote(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> order(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> listOrders(const drogon::HttpRequestPtr& req);

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminRates(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> publishManual(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> confirmBatch(const drogon::HttpRequestPtr& req,
                                                   const std::string& batchId);
drogon::Task<drogon::HttpResponsePtr> collectNow(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> adminSources(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateSource(const drogon::HttpRequestPtr& req,
                                                   const std::string& sourceId);

// ---- 采集器（main.cc 定时调度；事务外 HTTP）----
// 返回落库批次 public 信息；失败返回空串（调用方记日志）。
drogon::Task<std::string> collectBoc();
void startScheduler();

}  // namespace bank::fx