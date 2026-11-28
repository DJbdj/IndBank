#pragma once

// =====================================================================
// 基础统计（CP5 / B8a，接口清单 §3.12 / §3.13）
//   GET /stats/transactions   收支趋势（按日折线）+ 分类汇总（柱状/饼图数据源）
//   GET /stats/investment     投资收益（存款利息/理财/基金；已实现与浮动分列 BR-STAT-01）
//   GET /stats/credit-card    信用卡账单统计（月度消费/还款/未还）
//   GET /admin/stats          全行业务统计（管理端概览）
// 统计只返回聚合结果不返回全量明细（§1）；金额 Decimal 字符串；
// 聚合全部 SQL 完成（D14 3s 目标；EXPLAIN 取证 CP8）。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::stats {

drogon::Task<drogon::HttpResponsePtr> transactionStats(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> investmentStats(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> creditCardStats(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> adminStats(const drogon::HttpRequestPtr& req);
// CP8（B8b）：总资产分块（CNY/外币折CNY/加密模拟，不重复计入 BR-STAT-02）
// + 外汇兑换统计 + 加密资产统计
drogon::Task<drogon::HttpResponsePtr> assetStats(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> fxStats(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> cryptoStats(const drogon::HttpRequestPtr& req);
// CP8（B9）：系统参数查询与范围内调整（FR-ADM-08）
drogon::Task<drogon::HttpResponsePtr> systemConfig(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateConfig(const drogon::HttpRequestPtr& req,
                                                   const std::string& key);

}  // namespace bank::stats