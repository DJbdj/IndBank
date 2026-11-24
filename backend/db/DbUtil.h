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

#include <algorithm>
#include <memory>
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

// 死锁判定（MariaDB 1213 / 锁等待超时 1205）：B6 转账重试的触发条件
inline bool isRetryableLockError(const drogon::orm::DrogonDbException& e)
{
    const std::string what = e.base().what();
    return what.find("Deadlock found") != std::string::npos ||
           what.find("Lock wait timeout") != std::string::npos;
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