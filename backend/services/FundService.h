#pragma once

// =====================================================================
// 资金引擎 Part1（B6，接口清单 §3.5 / §4.1）
//   POST /transfers/validate-recipient  收款账户校验（脱敏回显）
//   POST /transfers                     转账：同一事务内
//       幂等检查 → 归属/状态/交易密码/余额/单笔与日累计限额
//       → 扣款 + 入账 + 借贷双流水 + 限额累加 + 审计 + 幂等回写
//   GET  /transactions                  本人交易列表（筛选/分页，基础版）
//   GET  /transactions/{id}             本人交易详情/回单（含双流水）
// 硬约束：固定锁序（account_id 升序 FOR UPDATE）+ 死锁/锁超时重试；
//         金额运算全部在 SQL DECIMAL 内完成（AGENTS §4）；
//         成功交易不可改只可冲正（BR-TXN-04，冲正接口 Part2/后续批次）。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::fund {

drogon::Task<drogon::HttpResponsePtr> validateRecipient(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> transfer(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> listTransactions(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> transactionDetail(const drogon::HttpRequestPtr& req,
                                                        const std::string& publicId);

}  // namespace bank::fund