#pragma once

// =====================================================================
// 存款业务（CP2 / C1，接口清单 §3.6 / §3.13）
//   GET  /deposit-products               产品列表（ACTIVE）
//   POST /deposits                       定期存入（幂等；起存/状态/余额校验）
//   GET  /deposits                       本人合同列表（状态筛选，分页）
//   POST /deposits/{id}/early-withdraw   提前支取（活期利率，幂等）
//   POST /deposits/{id}/withdraw         到期支取（合同利率，幂等）
//   GET  /deposits/{id}/interest         合同利息记录
//   管理端：产品 CRUD（调息只影响新合同 BR-DEP-06；停用不可新购）
// 计息口径：单利 算头不算尾 实际天数/365（BR-DEP-02）；
// 到期批量走 CP2 批处理框架（sp_settle_deposit_maturity），本服务只做手工支取。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::deposit {

drogon::Task<drogon::HttpResponsePtr> listProducts(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> openDeposit(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> listContracts(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> earlyWithdraw(const drogon::HttpRequestPtr& req,
                                                    const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> withdraw(const drogon::HttpRequestPtr& req,
                                               const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> interestRecords(const drogon::HttpRequestPtr& req,
                                                      const std::string& publicId);

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminProducts(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createProduct(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateProduct(const drogon::HttpRequestPtr& req,
                                                    const std::string& publicId);

}  // namespace bank::deposit