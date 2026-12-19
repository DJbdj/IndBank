#pragma once

// =====================================================================
// 账户与银行卡服务（B5，FR-ACCT-01~10 / BR-ACC-01~06）
// 状态机（13.1）：ACTIVE→FROZEN/LOST/CLOSED；FROZEN/LOST→ACTIVE；CLOSED 终态。
// 申请状态（PENDING/APPROVED/REJECTED/CANCELLED）不进入账户状态机（BR-ACC-02）。
// 挂失即时生效（账户+卡联动 LOST）；解挂/销户/解冻走审核；冻结管理员即时+原因必填。
// 状态留痕由触发器写入，服务层同事务回填 reason/approval_id/operator_id。
// =====================================================================

#include <drogon/drogon.h>

#include <cstdint>
#include <memory>
#include <string>

namespace bank::account {

// ---- 用户侧 ----
drogon::Task<drogon::HttpResponsePtr> applyOpen(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> listApplications(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> detail(const drogon::HttpRequestPtr& req,
                                             const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> setDefaultAlias(const drogon::HttpRequestPtr& req,
                                                      const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> listCards(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> revealCard(const drogon::HttpRequestPtr& req,
                                                 const std::string& cardPublicId);
drogon::Task<drogon::HttpResponsePtr> lossCard(const drogon::HttpRequestPtr& req,
                                               const std::string& cardPublicId);
drogon::Task<drogon::HttpResponsePtr> applyUnloss(const drogon::HttpRequestPtr& req,
                                                  const std::string& cardPublicId);
drogon::Task<drogon::HttpResponsePtr> applyClose(const drogon::HttpRequestPtr& req,
                                                 const std::string& accountPublicId);

// ---- 管理侧 ----
drogon::Task<drogon::HttpResponsePtr> adminList(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> freeze(const drogon::HttpRequestPtr& req,
                                             const std::string& accountPublicId);
drogon::Task<drogon::HttpResponsePtr> initUnfreeze(const drogon::HttpRequestPtr& req,
                                                   const std::string& accountPublicId);

// ---- 供审核服务复用（调用方事务内）----
// 销户条件校验（BR-ACC-04）：返回空串=满足；否则为用户可理解拒绝原因
drogon::Task<std::string> closeBlockReason(
    const std::shared_ptr<drogon::orm::Transaction>& tr, int64_t accountId);
// 状态迁移（校验状态机 + 触发器留痕回填）；非法迁移抛 std::runtime_error(40902 语义)
drogon::Task<> changeStatus(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t accountId,
    const std::string& from,
    const std::string& to,
    const std::string& reason,
    int64_t approvalId,
    int64_t operatorId,
    bool alsoCard);
// 开户审核通过：建户+建卡+限额默认行（M2 复查在调用方）
drogon::Task<int64_t> createAccountWithCard(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId,
    const std::string& currencyCode);
// 建立审核记录（B5 框架，CP1 起跨模块复用）：APV 取号 + PENDING 行，调用方事务内
drogon::Task<> insertApproval(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    const std::string& bizType,
    int64_t bizId,
    const std::string& detailJson,
    int64_t applicantId);
// 同业务对象是否已有 PENDING 审核（重复申请 40901 判定）
drogon::Task<bool> hasPending(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    const std::string& bizType,
    int64_t bizId);

}  // namespace bank::account