#include "services/FundService.h"

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Decimal.h"
#include "common/Mask.h"
#include "common/Numbers.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/AuthService.h"
#include "services/IdempotencyService.h"

#include <sstream>
#include <vector>

namespace bank::fund {

using drogon::HttpResponsePtr;
using drogon::orm::Transaction;

namespace {

// 业务失败统一出口：throw 后在 catch 中显式 rollback，
// 避免「析构提交」把幂等占位行/半程写操作落库（BR-GEN-04）。
struct FundFail {
    int code;
    std::string msg;
};

bool allDigits(const std::string& s)
{
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return !s.empty();
}

bool isDate10(const std::string& s)
{
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (s[i] < '0' || s[i] > '9') return false;
    const int mo = (s[5] - '0') * 10 + (s[6] - '0');
    const int dy = (s[8] - '0') * 10 + (s[9] - '0');
    return mo >= 1 && mo <= 12 && dy >= 1 && dy <= 31;
}

// 请求体规范化摘要（固定字段序，幂等「同内容」判定依据）
std::string digestOf(const std::string& from, const std::string& to,
                     const std::string& amount, const std::string& pwd,
                     const std::string& remark)
{
    Json::Value canon;
    canon["from_account_id"] = from;
    canon["to_account_no"] = to;
    canon["amount"] = amount;
    canon["trade_password"] = pwd;
    canon["remark"] = remark;
    Json::FastWriter w;
    return crypto::sha256Hex(w.write(canon));
}

constexpr const char* kTxnTypes[] = {
    "TRANSFER", "PAYMENT", "DEPOSIT_IN", "DEPOSIT_OUT", "WM_BUY", "WM_REDEEM",
    "FUND_SUB", "FUND_REDEEM", "FX_EXCHANGE", "CRYPTO_BUY", "CRYPTO_SELL",
    "CARD_PAY", "CARD_REPAY", "DEMO_DEPOSIT", "INTEREST", "REVERSAL"};

}  // namespace

drogon::Task<HttpResponsePtr> validateRecipient(const drogon::HttpRequestPtr& req)
{
    std::string toNo;
    try {
        const auto& body = validate::jsonObject(req);
        toNo = validate::requireString(body, "to_account_no", 16, 16, "收款账号");
        if (!allDigits(toNo))
            co_return failAuto(err::kBadRequest, "收款账号须为 16 位数字");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto r = co_await db->execSqlCoro(
            "SELECT a.account_no, a.currency_code, a.status, u.real_name "
            "FROM bank_account a JOIN `user` u ON u.user_id = a.user_id "
            "WHERE a.account_no = ?",
            toNo);
        Json::Value data;
        if (r.empty()) {
            data["exists"] = false;
            co_return ok(data);
        }
        data["exists"] = true;
        data["account_no_masked"] = mask::cardNo(r[0]["account_no"].as<std::string>());
        data["payee_name"] = mask::name(r[0]["real_name"].as<std::string>());
        data["currency_code"] = r[0]["currency_code"].as<std::string>();
        data["status"] = r[0]["status"].as<std::string>();
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "validate recipient db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> transfer(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string fromPublic, toNo, amount, tradePwd, remark;
    try {
        const auto& body = validate::jsonObject(req);
        fromPublic = validate::requireString(body, "from_account_id", 36, 36, "转出账户");
        toNo = validate::requireString(body, "to_account_no", 16, 16, "收款账号");
        amount = validate::requireString(body, "amount", 1, 20, "金额");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        remark = validate::optionalString(body, "remark", 128, "备注");
        if (!allDigits(toNo))
            co_return failAuto(err::kBadRequest, "收款账号须为 16 位数字");
        if (!decimal::isPositiveAmount(amount))
            co_return failAuto(err::kBadRequest, "金额须为大于 0 的数字，最多两位小数");
        if (!allDigits(tradePwd))
            co_return failAuto(err::kBadRequest, "交易密码须为 6 位数字");
        if (idemKey.empty())
            co_return failAuto(err::kBadRequest, "缺少幂等键 Idempotency-Key");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    const std::string digest = digestOf(fromPublic, toNo, amount, tradePwd, remark);

    // 死锁/锁超时重试（固定锁序已消除主要来源，重试兜底交叉并发）
    for (int attempt = 0; attempt < 3; ++attempt) {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        try {
            const auto ck = co_await idem::check(tr, userId, "/api/v1/transfers", idemKey, digest);
            if (ck.kind == idem::CheckKind::Replay) {
                Json::Value cached;
                Json::CharReaderBuilder rb;
                std::string errs;
                std::istringstream ss(ck.cachedBody);
                if (!Json::parseFromStream(rb, ss, &cached, &errs))
                    co_return failAuto(err::kInternalError, "幂等回放数据损坏");
                co_await db::commit(std::move(tr));
                co_return ok(cached);
            }
            if (ck.kind == idem::CheckKind::Conflict)
                throw FundFail{err::kConflict, "幂等键与已有请求内容不一致，拒绝执行"};
            if (ck.kind == idem::CheckKind::InProgress)
                throw FundFail{err::kConflict, "同键请求正在处理中，请勿重复提交"};

            // 归属 + 收款户解析（锁前粗查，锁后复核状态）
            auto fr = co_await tr->execSqlCoro(
                "SELECT account_id, currency_code FROM bank_account "
                "WHERE public_id = ? AND user_id = ?",
                fromPublic, userId);
            if (fr.empty())
                throw FundFail{err::kForbidden, "转出账户不存在或不属于本人"};
            const int64_t fromId = fr[0]["account_id"].as<int64_t>();
            const std::string ccy = fr[0]["currency_code"].as<std::string>();

            auto to = co_await tr->execSqlCoro(
                "SELECT account_id, currency_code, status, account_no "
                "FROM bank_account WHERE account_no = ?",
                toNo);
            if (to.empty())
                throw FundFail{err::kBadRequest, "收款账户不存在"};
            const int64_t toId = to[0]["account_id"].as<int64_t>();
            if (toId == fromId)
                throw FundFail{err::kBadRequest, "不能向同一账户转账"};
            if (to[0]["currency_code"].as<std::string>() != ccy)
                throw FundFail{err::kBadRequest, "不支持跨币种转账，请使用外汇兑换"};

            // 固定锁序：account_id 升序 FOR UPDATE（BR-GEN-12）
            const auto locks = co_await db::lockAccountsForUpdate(tr, {fromId, toId});
            if (locks.size() != 2)
                throw FundFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
            std::string fromStatus, toStatus;
            for (const auto& row : locks) {
                if (row["account_id"].as<int64_t>() == fromId)
                    fromStatus = row["status"].as<std::string>();
                else
                    toStatus = row["status"].as<std::string>();
            }
            if (fromStatus != "ACTIVE")
                throw FundFail{err::kStatusInvalid, "转出账户非正常状态（冻结/挂失/销户），禁止转出"};
            if (toStatus != "ACTIVE")
                throw FundFail{err::kStatusInvalid, "收款账户非正常状态，无法入账"};

            // 交易密码（事务内计次/锁定，B4 复用）
            const int tv = co_await auth::verifyTradePassword(tr, userId, tradePwd);
            if (tv == err::kTradePwdError)
                throw FundFail{err::kTradePwdError, "交易密码错误"};
            if (tv == err::kUnauthorized)
                throw FundFail{err::kUnauthorized, "交易密码已锁定，请稍后再试"};
            if (tv == err::kNotFound)
                throw FundFail{err::kBadRequest, "尚未设置交易密码，请先在安全中心设置"};
            if (tv != 0)
                throw FundFail{err::kInternalError, "交易密码校验异常"};

            // 可用余额（SQL DECIMAL 比较，禁止浮点）
            auto bal = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) <= balance - frozen_amount) AS ok "
                "FROM bank_account WHERE account_id = ?",
                amount, fromId);
            if (bal[0]["ok"].as<int>() == 0)
                throw FundFail{err::kBalanceInsufficient, "可用余额不足"};

            // 限额：缺行惰性建（开户快照同源 limit_config）+ 日累计惰性重置（D9 原子）
            co_await tr->execSqlCoro(
                "INSERT IGNORE INTO user_limit(user_id, txn_type, per_txn_limit, daily_limit, used_amount, used_date) "
                "SELECT ?, 'TRANSFER', per_txn_default, daily_default, 0, CURDATE() "
                "FROM limit_config WHERE txn_type = 'TRANSFER' AND is_enabled = 1",
                userId);
            auto lim = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) > per_txn_limit) AS over_per, "
                "       (CASE WHEN used_date <> CURDATE() THEN 0 ELSE used_amount END "
                "        + CAST(? AS DECIMAL(18,2)) > daily_limit) AS over_daily "
                "FROM user_limit WHERE user_id = ? AND txn_type = 'TRANSFER' FOR UPDATE",
                amount, amount, userId);
            if (lim.empty())
                throw FundFail{err::kStatusInvalid, "转账服务已暂停，请联系管理员"};
            if (lim[0]["over_per"].as<int>() != 0)
                throw FundFail{err::kLimitExceeded, "超过单笔转账限额"};
            if (lim[0]["over_daily"].as<int>() != 0)
                throw FundFail{err::kLimitExceeded, "超过日累计转账限额"};

            // 交易主记录 + 扣款/入账 + 借贷双流水（同一事务，BR-GEN-03）
            const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
            const std::string txnPublic = crypto::uuidV4();
            const std::string maskedTo = mask::cardNo(toNo);
            co_await tr->execSqlCoro(
                "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, "
                "currency_code, status, counterparty_snapshot, remark, txn_time) "
                "VALUES(?, ?, ?, 'TRANSFER', ?, ?, 'SUCCESS', ?, ?, NOW(3))",
                txnPublic, txnNo, userId, amount, ccy, maskedTo,
                remark.empty() ? std::optional<std::string>{} : std::optional<std::string>{remark});
            const auto txnIdRow = co_await tr->execSqlCoro(
                "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS txn_time "
                "FROM `transaction` WHERE public_id = ?",
                txnPublic);
            const int64_t txnId = txnIdRow[0]["txn_id"].as<int64_t>();

            auto debit = co_await tr->execSqlCoro(
                "UPDATE bank_account SET balance = balance - CAST(? AS DECIMAL(18,2)) "
                "WHERE account_id = ? AND balance - frozen_amount >= CAST(? AS DECIMAL(18,2))",
                amount, fromId, amount);
            if (debit.affectedRows() != 1)
                throw FundFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
            auto credit = co_await tr->execSqlCoro(
                "UPDATE bank_account SET balance = balance + CAST(? AS DECIMAL(18,2)) "
                "WHERE account_id = ?",
                amount, toId);
            if (credit.affectedRows() != 1)
                throw FundFail{err::kInternalError, "入账失败"};
            auto afterFrom = co_await tr->execSqlCoro(
                "SELECT balance FROM bank_account WHERE account_id = ?", fromId);
            auto afterTo = co_await tr->execSqlCoro(
                "SELECT balance FROM bank_account WHERE account_id = ?", toId);
            const std::string balFrom = afterFrom[0]["balance"].as<std::string>();
            const std::string balTo = afterTo[0]["balance"].as<std::string>();
            co_await tr->execSqlCoro(
                "INSERT INTO account_flow(account_id, txn_id, direction, amount, currency_code, balance_after, flow_time) "
                "VALUES(?, ?, 'DEBIT', ?, ?, ?, NOW(3))",
                fromId, txnId, amount, ccy, balFrom);
            co_await tr->execSqlCoro(
                "INSERT INTO account_flow(account_id, txn_id, direction, amount, currency_code, balance_after, flow_time) "
                "VALUES(?, ?, 'CREDIT', ?, ?, ?, NOW(3))",
                toId, txnId, amount, ccy, balTo);
            co_await tr->execSqlCoro(
                "UPDATE user_limit SET used_amount = CASE WHEN used_date <> CURDATE() "
                "THEN CAST(? AS DECIMAL(18,2)) ELSE used_amount + CAST(? AS DECIMAL(18,2)) END, "
                "used_date = CURDATE() WHERE user_id = ? AND txn_type = 'TRANSFER'",
                amount, amount, userId);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "TRANSFER";
            e.objectType = "TRANSACTION";
            e.objectId = txnPublic;
            e.afterValue = amount + " " + ccy + " -> " + maskedTo;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            Json::Value data;
            data["public_id"] = txnPublic;
            data["txn_no"] = txnNo;
            data["amount"] = amount;
            data["currency_code"] = ccy;
            data["status"] = "SUCCESS";
            data["counterparty_masked"] = maskedTo;
            data["txn_time"] = txnIdRow[0]["txn_time"].as<std::string>();
            data["balance_after"] = balFrom;
            Json::FastWriter w;
            co_await idem::storeResult(tr, ck.idemId, w.write(data));

            const bool committed = co_await db::commit(std::move(tr));
            if (!committed)
                co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
            co_return ok(data);
        }
        catch (const FundFail& f) {
            tr->rollback();
            co_return failAuto(f.code, f.msg);
        }
        catch (const validate::ValidationError& e) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, e.what());
        }
        catch (const drogon::orm::DrogonDbException& e) {
            tr->rollback();
            if (db::isRetryableLockError(e) && attempt < 2) {
                LOG_WARN << "transfer lock retry " << (attempt + 1) << ": " << e.base().what();
                continue;
            }
            LOG_ERROR << "transfer db error: " << e.base().what();
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        }
        catch (const std::runtime_error& e) {
            tr->rollback();
            LOG_ERROR << "transfer error: " << e.what();
            co_return failAuto(err::kInternalError, "服务器内部错误");
        }
    }
    co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
}

drogon::Task<HttpResponsePtr> listTransactions(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string txnType, status, startDate, endDate;
    try {
        pg = Paging::fromRequest(req);
        txnType = validate::queryEnum(
            req, "txn_type",
            std::vector<std::string>(std::begin(kTxnTypes), std::end(kTxnTypes)),
            "交易类型筛选");
        status = validate::queryEnum(req, "status",
                                     {"PENDING", "SUCCESS", "FAILED", "REVERSED"}, "状态筛选");
        startDate = req->getParameter("start_date");
        endDate = req->getParameter("end_date");
        if (!startDate.empty() && !isDate10(startDate))
            co_return failAuto(err::kBadRequest, "开始日期格式须为 YYYY-MM-DD");
        if (!endDate.empty() && !isDate10(endDate))
            co_return failAuto(err::kBadRequest, "结束日期格式须为 YYYY-MM-DD");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM `transaction` "
            "WHERE user_id = ? AND (txn_type = ? OR ? = '') AND (status = ? OR ? = '') "
            "AND (? = '' OR txn_time >= ?) AND (? = '' OR txn_time < DATE_ADD(?, INTERVAL 1 DAY))",
            userId, txnType, txnType, status, status,
            startDate, startDate, endDate, endDate);
        const int64_t total = c[0]["n"].as<int64_t>();
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, txn_no, txn_type, amount, currency_code, status, "
            "       counterparty_snapshot, remark, "
            "       DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS txn_time "
            "FROM `transaction` "
            "WHERE user_id = ? AND (txn_type = ? OR ? = '') AND (status = ? OR ? = '') "
            "AND (? = '' OR txn_time >= ?) AND (? = '' OR txn_time < DATE_ADD(?, INTERVAL 1 DAY)) "
            "ORDER BY txn_time DESC, txn_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, txnType, txnType, status, status,
            startDate, startDate, endDate, endDate);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["txn_no"] = row["txn_no"].as<std::string>();
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["amount"] = row["amount"].as<std::string>();
            item["currency_code"] = row["currency_code"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["counterparty_snapshot"] = row["counterparty_snapshot"].isNull()
                                                ? "" : row["counterparty_snapshot"].as<std::string>();
            item["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
            item["txn_time"] = row["txn_time"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, total, pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "transaction list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> transactionDetail(const drogon::HttpRequestPtr& req,
                                                const std::string& publicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto r = co_await db->execSqlCoro(
            "SELECT txn_id, public_id, txn_no, txn_type, amount, currency_code, status, "
            "       counterparty_snapshot, remark, "
            "       DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS txn_time "
            "FROM `transaction` WHERE public_id = ? AND user_id = ?",
            publicId, userId);
        if (r.empty())
            co_return failAuto(err::kForbidden, "交易不存在或不属于本人");
        const auto row = r[0];
        Json::Value data;
        data["public_id"] = row["public_id"].as<std::string>();
        data["txn_no"] = row["txn_no"].as<std::string>();
        data["txn_type"] = row["txn_type"].as<std::string>();
        data["amount"] = row["amount"].as<std::string>();
        data["currency_code"] = row["currency_code"].as<std::string>();
        data["status"] = row["status"].as<std::string>();
        data["counterparty_snapshot"] = row["counterparty_snapshot"].isNull()
                                            ? "" : row["counterparty_snapshot"].as<std::string>();
        data["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
        data["txn_time"] = row["txn_time"].as<std::string>();
        auto flows = co_await db->execSqlCoro(
            "SELECT f.direction, f.amount, f.currency_code, f.balance_after, "
            "       a.public_id AS account_public_id, a.account_no, "
            "       DATE_FORMAT(f.flow_time, '%Y-%m-%d %H:%i:%s') AS flow_time "
            "FROM account_flow f JOIN bank_account a ON a.account_id = f.account_id "
            "WHERE f.txn_id = ? ORDER BY f.flow_id",
            row["txn_id"].as<int64_t>());
        Json::Value fl(Json::arrayValue);
        for (const auto& f : flows) {
            Json::Value item;
            item["direction"] = f["direction"].as<std::string>();
            item["amount"] = f["amount"].as<std::string>();
            item["currency_code"] = f["currency_code"].as<std::string>();
            item["balance_after"] = f["balance_after"].as<std::string>();
            item["account_public_id"] = f["account_public_id"].as<std::string>();
            item["account_no_masked"] = mask::cardNo(f["account_no"].as<std::string>());
            item["flow_time"] = f["flow_time"].as<std::string>();
            fl.append(item);
        }
        data["flows"] = fl;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "transaction detail db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::fund