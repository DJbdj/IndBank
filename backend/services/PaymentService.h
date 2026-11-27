#pragma once

// =====================================================================
// 资金引擎 Part2（CP1，接口清单 §3.3 / §3.4 / §3.5 / §3.13）
//   POST /accounts/{id}/simulated-deposit  模拟入金（演示，限额，幂等）
//   POST /payments                         商户消费（借记 PAYMENT / 信用 CARD_PAY）
//   GET  /merchants                        模拟商户列表（ACTIVE）
//   GET  /limits                           四类限额查询（缺行按 limit_config 默认）
//   PUT  /limits                           调整个人限额（系统上限内，交易密码）
//   GET  /limits/usage                     限额使用统计（日累计）
//   管理端：商户 CRUD（停用不删除）/ 限额配置查询与维护
// 硬约束：信用卡消费不产生账户流水（D7）；金额运算全部 SQL DECIMAL（AGENTS §4）。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::payment {

drogon::Task<drogon::HttpResponsePtr> simulatedDeposit(const drogon::HttpRequestPtr& req,
                                                       const std::string& accountPublicId);
drogon::Task<drogon::HttpResponsePtr> pay(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> listMerchants(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> listLimits(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateLimit(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> limitUsage(const drogon::HttpRequestPtr& req);

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminMerchants(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createMerchant(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateMerchant(const drogon::HttpRequestPtr& req,
                                                     const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> adminLimits(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateLimitConfig(const drogon::HttpRequestPtr& req,
                                                        const std::string& txnType);

}  // namespace bank::payment