#pragma once

// =====================================================================
// 数据库访问助手（B3 公共底座，AGENTS §9）
//   - 所有【多语句】写操作在事务中；单语句写依赖 MariaDB 单语句原子性。
//   - Drogon 1.9.13 的 Transaction 没有 commit()：shared_ptr 析构时提交，
//     rollback() 显式回滚；commit 结果经 setCommitCallback 通知。
//     commit() 等待器把「析构提交」包装成可 co_await 的 bool，
//     资金接口必须确认提交成功后才能向客户端返回成功（B6 复用）。
//   - 账户固定锁序：按 account_id 升序逐行 SELECT ... FOR UPDATE，
//     消除转账双向并发死锁的主要来源（配合死锁重试）。
// =====================================================================

#include <drogon/drogon.h>
#include <drogon/orm/DbClient.h>
#include <drogon/utils/coroutine.h>

#include "common/ApiResponse.h"
#include "common/Validate.h"
#include "services/AuthService.h"
#include "services/IdempotencyService.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace bank::db {

inline drogon::orm::DbClientPtr bankDb()
{
    return drogon::app().getDbClient("bank");
}

// ---------------------------------------------------------------------
// commit 等待器：释放事务对象触发析构提交，等待 commit 回调。
// ⚠️ 只能在成功路径调用；已 rollback（含 SQL 异常自动回滚）的事务
//    永远不会触发 commit 回调，调用会挂起 —— 失败路径直接丢弃对象。
// ---------------------------------------------------------------------
struct CommitAwaiter : drogon::CallbackAwaiter<bool> {
    explicit CommitAwaiter(std::shared_ptr<drogon::orm::Transaction> tr)
        : trans_(std::move(tr)) {}

    void await_suspend(std::coroutine_handle<> handle)
    {
        trans_->setCommitCallback([this, handle](bool ok) {
            setValue(ok);
            handle.resume();
        });
        trans_.reset();  // 析构 → 提交
    }

private:
    std::shared_ptr<drogon::orm::Transaction> trans_;
};

inline drogon::Task<bool> commit(std::shared_ptr<drogon::orm::Transaction> trans)
{
    CommitAwaiter awaiter{std::move(trans)};
    co_return co_await awaiter;
}

// 死锁判定（MariaDB 1213 / 锁等待超时 1205 / 1020 行版本变化）：B6 转账重试的触发条件。
// 1020 "Record has changed since last read"：InnoDB 乐观锁在 FOR UPDATE 读时行已被
// 并发事务改写（CP9 双电池并行实测触发）——事务已回滚，重放整个事务安全。
inline bool isRetryableLockError(const drogon::orm::DrogonDbException& e)
{
    const std::string what = e.base().what();
    return what.find("Deadlock found") != std::string::npos ||
           what.find("Lock wait timeout") != std::string::npos ||
           what.find("Record has changed since last read") != std::string::npos;
}

// ---------------------------------------------------------------------
// 账户固定锁序：ids 去重 + 升序，逐行 FOR UPDATE。
// 返回行顺序与锁顺序一致；任一账户不存在时返回空（调用方决定 40301/40401）。
// ---------------------------------------------------------------------
inline drogon::Task<std::vector<drogon::orm::Row>> lockAccountsForUpdate(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    std::vector<int64_t> accountIds)
{
    std::sort(accountIds.begin(), accountIds.end());
    accountIds.erase(std::unique(accountIds.begin(), accountIds.end()), accountIds.end());

    std::vector<drogon::orm::Row> rows;
    rows.reserve(accountIds.size());
    for (int64_t id : accountIds) {
        auto r = co_await tr->execSqlCoro(
            "SELECT account_id, public_id, user_id, currency_code, balance, "
            "       frozen_amount, status "
            "FROM bank_account WHERE account_id = ? FOR UPDATE",
            id);
        if (r.empty()) co_return {};  // 有账户不存在 → 整体失败，不部分加锁
        rows.push_back(r[0]);
    }
    co_return rows;
}

// ---------------------------------------------------------------------
// 资金流水公共写入（CP1 起跨模块复用：消费/存款/理财/基金/信用卡还款）。
// 调用方须已持有账户行锁（lockAccountsForUpdate / FOR UPDATE）。
// 金额一律以十进制字符串传入，运算全部在 SQL DECIMAL 内（AGENTS §4）。
// ---------------------------------------------------------------------

// 扣款：余额守卫 UPDATE + affectedRows 复核（并发双花防线）；失败返回 false
inline drogon::Task<bool> debitAccount(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t accountId, const std::string& amount)
{
    auto r = co_await tr->execSqlCoro(
        "UPDATE bank_account SET balance = balance - CAST(? AS DECIMAL(18,2)) "
        "WHERE account_id = ? AND balance - frozen_amount >= CAST(? AS DECIMAL(18,2))",
        amount, accountId, amount);
    co_return r.affectedRows() == 1;
}

// 入账（无守卫；调用方保证账户状态可入账）
inline drogon::Task<bool> creditAccount(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t accountId, const std::string& amount)
{
    auto r = co_await tr->execSqlCoro(
        "UPDATE bank_account SET balance = balance + CAST(? AS DECIMAL(18,2)) "
        "WHERE account_id = ?",
        amount, accountId);
    co_return r.affectedRows() == 1;
}

// 交易后余额（DECIMAL 字符串直取）
inline drogon::Task<std::string> balanceOf(
    const std::shared_ptr<drogon::orm::Transaction>& tr, int64_t accountId)
{
    auto r = co_await tr->execSqlCoro(
        "SELECT balance FROM bank_account WHERE account_id = ?", accountId);
    co_return r.empty() ? std::string{} : r[0]["balance"].as<std::string>();
}

// 单条借贷流水（只追加不改不删，BR-GEN-05）；balanceAfter 由调用方在 UPDATE 后读取
inline drogon::Task<> insertFlow(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t accountId, int64_t txnId,
    const std::string& direction,  // DEBIT / CREDIT
    const std::string& amount, const std::string& currency,
    const std::string& balanceAfter)
{
    co_await tr->execSqlCoro(
        "INSERT INTO account_flow(account_id, txn_id, direction, amount, currency_code, balance_after, flow_time) "
        "VALUES(?, ?, ?, ?, ?, ?, NOW(3))",
        accountId, txnId, direction, amount, currency, balanceAfter);
    co_return;
}

// 限额检查 + 累加（D9：缺行惰性建 + 日累计惰性重置，单语句原子）。
// 返回 0=通过；40902=该类交易已停用；40003 语义由 overPer/overDaily 输出，
// 调用方按业务给文案。检查在 FOR UPDATE 持锁下执行，累加须在同一事务成功路径调用。
inline drogon::Task<int> checkLimit(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId, const std::string& txnType, const std::string& amount,
    bool& overPer, bool& overDaily)
{
    co_await tr->execSqlCoro(
        "INSERT IGNORE INTO user_limit(user_id, txn_type, per_txn_limit, daily_limit, used_amount, used_date) "
        "SELECT ?, ?, per_txn_default, daily_default, 0, CURDATE() "
        "FROM limit_config WHERE txn_type = ? AND is_enabled = 1",
        userId, txnType, txnType);
    auto lim = co_await tr->execSqlCoro(
        "SELECT (CAST(? AS DECIMAL(18,2)) > per_txn_limit) AS over_per, "
        "       (CASE WHEN used_date <> CURDATE() THEN 0 ELSE used_amount END "
        "        + CAST(? AS DECIMAL(18,2)) > daily_limit) AS over_daily "
        "FROM user_limit WHERE user_id = ? AND txn_type = ? FOR UPDATE",
        amount, amount, userId, txnType);
    if (lim.empty()) co_return 40902;
    overPer = lim[0]["over_per"].as<int>() != 0;
    overDaily = lim[0]["over_daily"].as<int>() != 0;
    co_return 0;
}

inline drogon::Task<> accrueLimit(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId, const std::string& txnType, const std::string& amount)
{
    co_await tr->execSqlCoro(
        "UPDATE user_limit SET used_amount = CASE WHEN used_date <> CURDATE() "
        "THEN CAST(? AS DECIMAL(18,2)) ELSE used_amount + CAST(? AS DECIMAL(18,2)) END, "
        "used_date = CURDATE() WHERE user_id = ? AND txn_type = ?",
        amount, amount, userId, txnType);
    co_return;
}

// ---------------------------------------------------------------------
// 资金接口公共骨架（CP1 抽出，消费/存款/理财/基金/信用卡还款复用）：
//   BizFail：业务失败统一出口，catch 中显式 rollback（防析构提交落占位行）
//   checkTradePwd：交易密码校验统一文案（B4 计次/锁定语义不变）
//   runFundOp：幂等 check → 业务体 → storeResult → commit 确认；
//              死锁/锁超时（1213/1205）重试最多 3 次；失败路径显式 rollback。
// ---------------------------------------------------------------------

struct BizFail {
    int code;
    std::string msg;
};

// 交易密码校验统一出口（0=过；文案与 B6 Part1 一致）
inline drogon::Task<> checkTradePwd(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId, const std::string& tradePwd)
{
    const int tv = co_await auth::verifyTradePassword(tr, userId, tradePwd);
    if (tv == err::kTradePwdError)
        throw BizFail{err::kTradePwdError, "交易密码错误"};
    if (tv == err::kUnauthorized)
        throw BizFail{err::kUnauthorized, "交易密码已锁定，请稍后再试"};
    if (tv == err::kNotFound)
        throw BizFail{err::kBadRequest, "尚未设置交易密码，请先在安全中心设置"};
    if (tv != 0)
        throw BizFail{err::kInternalError, "交易密码校验异常"};
    co_return;
}

template <typename Body>
drogon::Task<drogon::HttpResponsePtr> runFundOp(
    int64_t userId,
    const std::string& apiPath,
    const std::string& idemKey,
    const std::string& digest,
    const char* logTag,
    Body body)
{
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto tr = co_await bankDb()->newTransactionCoro();
        try {
            const auto ck = co_await idem::check(tr, userId, apiPath, idemKey, digest);
            if (ck.kind == idem::CheckKind::Replay) {
                Json::Value cached;
                Json::CharReaderBuilder rb;
                std::string errs;
                std::istringstream ss(ck.cachedBody);
                if (!Json::parseFromStream(rb, ss, &cached, &errs))
                    co_return failAuto(err::kInternalError, "幂等回放数据损坏");
                co_await commit(std::move(tr));
                co_return ok(cached);
            }
            if (ck.kind == idem::CheckKind::Conflict)
                throw BizFail{err::kConflict, "幂等键与已有请求内容不一致，拒绝执行"};
            if (ck.kind == idem::CheckKind::InProgress)
                throw BizFail{err::kConflict, "同键请求正在处理中，请勿重复提交"};

            Json::Value data = co_await body(tr);
            Json::FastWriter w;
            co_await idem::storeResult(tr, ck.idemId, w.write(data));
            const bool committed = co_await commit(std::move(tr));
            if (!committed)
                co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
            co_return ok(data);
        }
        catch (const BizFail& f) {
            tr->rollback();
            co_return failAuto(f.code, f.msg);
        }
        catch (const validate::ValidationError& e) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, e.what());
        }
        catch (const drogon::orm::DrogonDbException& e) {
            tr->rollback();
            if (isRetryableLockError(e) && attempt < 2) {
                LOG_WARN << logTag << " lock retry " << (attempt + 1) << ": " << e.base().what();
                continue;
            }
            LOG_ERROR << logTag << " db error: " << e.base().what();
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        }
        catch (const std::runtime_error& e) {
            tr->rollback();
            LOG_ERROR << logTag << " error: " << e.what();
            co_return failAuto(err::kInternalError, "服务器内部错误");
        }
    }
    co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
}

// 数据归属统一落点（报告 8.1 第 3 道）：
// 用户侧资源一律「存在且属于当前用户」才放行；不存在或不属本人统一 40301，
// 避免响应差异枚举探测。返回内部 account_id；0 表示校验失败。
inline drogon::Task<int64_t> ownedAccountId(
    const drogon::orm::DbClientPtr& client,
    int64_t userId,
    const std::string& publicId)
{
    auto r = co_await client->execSqlCoro(
        "SELECT account_id FROM bank_account WHERE public_id = ? AND user_id = ?",
        publicId, userId);
    co_return r.empty() ? 0 : r[0]["account_id"].as<int64_t>();
}

}  // namespace bank::db