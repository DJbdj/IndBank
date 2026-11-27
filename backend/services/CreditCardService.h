#pragma once

// =====================================================================
// 信用卡闭环（CP4 / C3，接口清单 §3.9 / §3.13）
//   GET  /card-products                    卡产品列表
//   POST /credit-card-applications         申请（复用 B5 审核框架 CREDIT_CARD）
//   GET  /credit-cards                     本人信用卡概览（脱敏）
//   GET  /credit-card-bills                账单查询（状态筛选，分页）
//   GET  /credit-card-bills/{id}/items     账单明细（商户快照）
//   POST /credit-card-payments             还款（部分/全额，幂等；恢复额度）
//   GET  /credit-card-transactions         信用卡交易记录（CARD_PAY/CARD_REPAY）
//   管理端：卡产品 CRUD
// 出账走 CP2 批处理框架 sp_generate_credit_card_bill（每月账单日，按卡+账期幂等）。
// 审核通过建卡：ApprovalService CREDIT_CARD 分支调用本服务 createCardForApplication。
// D7：信用卡消费不产生账户流水；还款产生借记账户 DEBIT 流水。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::credit {

drogon::Task<drogon::HttpResponsePtr> listCardProducts(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> apply(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> myCards(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> bills(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> billItems(const drogon::HttpRequestPtr& req,
                                                const std::string& billPublicId);
drogon::Task<drogon::HttpResponsePtr> repay(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> cardTransactions(const drogon::HttpRequestPtr& req);

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminCardProducts(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> createCardProduct(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> updateCardProduct(const drogon::HttpRequestPtr& req,
                                                        const std::string& publicId);

// ---- 供审核服务复用（调用方事务内；M3 唯一性由 DB 生成列保证）----
drogon::Task<std::string> createCardForApplication(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t applicationId, int64_t operatorId);

}  // namespace bank::credit