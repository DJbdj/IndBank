#include "services/PaymentService.h"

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
#include "services/ConfigService.h"

#include <vector>

namespace bank::payment {

using drogon::HttpResponsePtr;
using drogon::orm::Transaction;

namespace {

bool allDigits(const std::string& s)
{
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return !s.empty();
}

constexpr const char* kLimitTypes[] = {"TRANSFER", "PAYMENT", "FX", "CRYPTO_BUY"};

bool isLimitType(const std::string& s)
{
    for (const auto* t : kLimitTypes)
        if (s == t) return true;
    return false;
}

// 请求体规范化摘要（幂等「同内容」判定，FastWriter 固定字段序）
std::string digestOf(const Json::Value& canon)
{
    Json::FastWriter w;
    return crypto::sha256Hex(w.write(canon));
}

std::string attrStr(const drogon::HttpRequestPtr& req, const char* key)
{
    return req->attributes()->get<std::string>(key);
}

// "50000/50000" → 单笔/日累计上限（demo_deposit_limit，FR-ACCT-11）
bool parsePair(const std::string& s, std::string& a, std::string& b)
{
    const auto pos = s.find('/');
    if (pos == std::string::npos) return false;
    a = s.substr(0, pos);
    b = s.substr(pos + 1);
    return decimal::isPositiveAmount(a) && decimal::isPositiveAmount(b);
}

}  // namespace

// =====================================================================
// 模拟入金（FR-ACCT-11：演示资金注入；单笔/日累计限额 system_config 驱动）
// 幂等资金写接口：runFundOp 骨架（check → 业务 → storeResult → commit）
// =====================================================================
drogon::Task<HttpResponsePtr> simulatedDeposit(const drogon::HttpRequestPtr& req,
                                               const std::string& accountPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string amount, remark;
    try {
        const auto& body = validate::jsonObject(req);
        amount = validate::requireString(body, "amount", 1, 20, "金额");
        remark = validate::optionalString(body, "remark", 128, "备注");
        if (!decimal::isPositiveAmount(amount))
            co_return failAuto(err::kAmountInvalid, "金额须为大于 0 的数字，最多两位小数");
        if (idemKey.empty())
            co_return failAuto(err::kBadRequest, "缺少幂等键 Idempotency-Key");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    Json::Value canon;
    canon["account_id"] = accountPublicId;
    canon["amount"] = amount;
    canon["remark"] = remark;
    const std::string digest = digestOf(canon);

    // 演示限额参数（60s 缓存；单笔/日累计）
    const std::string pair = co_await ConfigService::instance().getString(
        "demo_deposit_limit", "50000/50000");
    std::string perMax, dailyMax;
    if (!parsePair(pair, perMax, dailyMax)) {
        perMax = "50000";
        dailyMax = "50000";
    }

    co_return co_await db::runFundOp(userId, "/api/v1/simulated-deposit", idemKey, digest,
                                     "simulated-deposit",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            auto ar = co_await tr->execSqlCoro(
                "SELECT account_id, currency_code FROM bank_account "
                "WHERE public_id = ? AND user_id = ?",
                accountPublicId, userId);
            if (ar.empty())
                throw db::BizFail{err::kForbidden, "账户不存在或不属于本人"};
            const int64_t accountId = ar[0]["account_id"].as<int64_t>();
            const std::string ccy = ar[0]["currency_code"].as<std::string>();

            const auto locks = co_await db::lockAccountsForUpdate(tr, {accountId});
            if (locks.empty())
                throw db::BizFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
            if (locks[0]["status"].as<std::string>() != "ACTIVE")
                throw db::BizFail{err::kStatusInvalid, "账户非正常状态，无法入金"};

            // 单笔限额
            auto per = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) > CAST(? AS DECIMAL(18,2))) AS over_limit",
                amount, perMax);
            if (per[0]["over_limit"].as<int>() != 0)
                throw db::BizFail{err::kLimitExceeded, "超过模拟入金单笔限额 " + perMax + " 元"};
            // 日累计（只计当日 SUCCESS 的 DEMO_DEPOSIT；同事务内 FOR UPDATE 已串行化）
            auto used = co_await tr->execSqlCoro(
                "SELECT IFNULL(SUM(amount), 0) AS s FROM `transaction` "
                "WHERE user_id = ? AND txn_type = 'DEMO_DEPOSIT' AND status = 'SUCCESS' "
                "AND txn_time >= CURDATE() AND txn_time < DATE_ADD(CURDATE(), INTERVAL 1 DAY)",
                userId);
            auto daily = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) + CAST(? AS DECIMAL(18,2)) "
                "        > CAST(? AS DECIMAL(18,2))) AS over_limit",
                used[0]["s"].as<std::string>(), amount, dailyMax);
            if (daily[0]["over_limit"].as<int>() != 0)
                throw db::BizFail{err::kLimitExceeded, "超过模拟入金日累计限额 " + dailyMax + " 元"};

            const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
            const std::string txnPublic = crypto::uuidV4();
            co_await tr->execSqlCoro(
                "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, "
                "currency_code, status, counterparty_snapshot, remark, txn_time) "
                "VALUES(?, ?, ?, 'DEMO_DEPOSIT', ?, ?, 'SUCCESS', '演示入金', ?, NOW(3))",
                txnPublic, txnNo, userId, amount, ccy,
                remark.empty() ? std::optional<std::string>{} : std::optional<std::string>{remark});
            const auto tid = co_await tr->execSqlCoro(
                "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
                "FROM `transaction` WHERE public_id = ?",
                txnPublic);
            const int64_t txnId = tid[0]["txn_id"].as<int64_t>();

            if (!co_await db::creditAccount(tr, accountId, amount))
                throw db::BizFail{err::kInternalError, "入账失败"};
            const std::string balAfter = co_await db::balanceOf(tr, accountId);
            co_await db::insertFlow(tr, accountId, txnId, "CREDIT", amount, ccy, balAfter);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "DEMO_DEPOSIT";
            e.objectType = "TRANSACTION";
            e.objectId = txnPublic;
            e.afterValue = amount + " " + ccy;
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
            data["txn_time"] = tid[0]["t"].as<std::string>();
            data["balance_after"] = balAfter;
            co_return data;
        });
}

// =====================================================================
// 商户消费（FR-TXN-03：借记 PAYMENT / 信用 CARD_PAY 双通道）
// 借记：余额守卫扣款 + DEBIT 流水 + PAYMENT 限额（D9）
// 信用：占用额度 used_limit（无账户流水 D7）；不计 PAYMENT 限额（额度即约束，登记）
// =====================================================================
drogon::Task<HttpResponsePtr> pay(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string channel, sourceId, merchantId, amount, tradePwd, remark;
    try {
        const auto& body = validate::jsonObject(req);
        channel = validate::requireEnum(body, "channel", {"DEBIT", "CREDIT"}, "支付通道");
        sourceId = validate::requireString(body, "source_id", 36, 36,
                                           channel == "DEBIT" ? "扣款账户" : "信用卡");
        merchantId = validate::requireString(body, "merchant_id", 36, 36, "商户");
        amount = validate::requireString(body, "amount", 1, 20, "金额");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        remark = validate::optionalString(body, "remark", 128, "备注");
        if (!decimal::isPositiveAmount(amount))
            co_return failAuto(err::kAmountInvalid, "金额须为大于 0 的数字，最多两位小数");
        if (!allDigits(tradePwd))
            co_return failAuto(err::kBadRequest, "交易密码须为 6 位数字");
        if (idemKey.empty())
            co_return failAuto(err::kBadRequest, "缺少幂等键 Idempotency-Key");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    Json::Value canon;
    canon["channel"] = channel;
    canon["source_id"] = sourceId;
    canon["merchant_id"] = merchantId;
    canon["amount"] = amount;
    canon["trade_password"] = tradePwd;
    canon["remark"] = remark;
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/payments", idemKey, digest, "payment",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            // 商户：存在且 ACTIVE（停用商户拒绝消费，BR-GEN-05）
            auto mr = co_await tr->execSqlCoro(
                "SELECT merchant_id, merchant_name, status FROM merchant WHERE public_id = ?",
                merchantId);
            if (mr.empty())
                throw db::BizFail{err::kNotFound, "商户不存在"};
            if (mr[0]["status"].as<std::string>() != "ACTIVE")
                throw db::BizFail{err::kStatusInvalid, "商户已停用，无法消费"};
            const int64_t mId = mr[0]["merchant_id"].as<int64_t>();
            const std::string mName = mr[0]["merchant_name"].as<std::string>();

            co_await db::checkTradePwd(tr, userId, tradePwd);

            const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
            const std::string txnPublic = crypto::uuidV4();
            Json::Value data;
            std::string balAfter;

            if (channel == "DEBIT") {
                auto ar = co_await tr->execSqlCoro(
                    "SELECT account_id, currency_code FROM bank_account "
                    "WHERE public_id = ? AND user_id = ?",
                    sourceId, userId);
                if (ar.empty())
                    throw db::BizFail{err::kForbidden, "扣款账户不存在或不属于本人"};
                const int64_t accountId = ar[0]["account_id"].as<int64_t>();
                const std::string ccy = ar[0]["currency_code"].as<std::string>();

                const auto locks = co_await db::lockAccountsForUpdate(tr, {accountId});
                if (locks.empty())
                    throw db::BizFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
                if (locks[0]["status"].as<std::string>() != "ACTIVE")
                    throw db::BizFail{err::kStatusInvalid,
                                      "账户非正常状态（冻结/挂失/销户），禁止消费"};

                auto bal = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,2)) <= balance - frozen_amount) AS ok "
                    "FROM bank_account WHERE account_id = ?",
                    amount, accountId);
                if (bal[0]["ok"].as<int>() == 0)
                    throw db::BizFail{err::kBalanceInsufficient, "可用余额不足"};

                bool overPer = false, overDaily = false;
                const int lc = co_await db::checkLimit(tr, userId, "PAYMENT", amount,
                                                       overPer, overDaily);
                if (lc == err::kStatusInvalid)
                    throw db::BizFail{err::kStatusInvalid, "消费服务已暂停，请联系管理员"};
                if (overPer)
                    throw db::BizFail{err::kLimitExceeded, "超过单笔消费限额"};
                if (overDaily)
                    throw db::BizFail{err::kLimitExceeded, "超过日累计消费限额"};

                co_await tr->execSqlCoro(
                    "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, "
                    "currency_code, merchant_id, status, counterparty_snapshot, remark, txn_time) "
                    "VALUES(?, ?, ?, 'PAYMENT', ?, ?, ?, 'SUCCESS', ?, ?, NOW(3))",
                    txnPublic, txnNo, userId, amount, ccy, mId, mName,
                    remark.empty() ? std::optional<std::string>{} : std::optional<std::string>{remark});
                const auto tid = co_await tr->execSqlCoro(
                    "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
                    "FROM `transaction` WHERE public_id = ?",
                    txnPublic);
                const int64_t txnId = tid[0]["txn_id"].as<int64_t>();

                if (!co_await db::debitAccount(tr, accountId, amount))
                    throw db::BizFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
                balAfter = co_await db::balanceOf(tr, accountId);
                co_await db::insertFlow(tr, accountId, txnId, "DEBIT", amount, ccy, balAfter);
                co_await db::accrueLimit(tr, userId, "PAYMENT", amount);

                data["currency_code"] = ccy;
                data["balance_after"] = balAfter;
                data["txn_time"] = tid[0]["t"].as<std::string>();
            } else {
                // 信用卡通道：行锁 + 状态 + 可用额度守卫 UPDATE（D7 无账户流水）
                auto cr = co_await tr->execSqlCoro(
                    "SELECT card_id, status FROM credit_card "
                    "WHERE public_id = ? AND user_id = ? FOR UPDATE",
                    sourceId, userId);
                if (cr.empty())
                    throw db::BizFail{err::kForbidden, "信用卡不存在或不属于本人"};
                if (cr[0]["status"].as<std::string>() != "ACTIVE")
                    throw db::BizFail{err::kStatusInvalid,
                                      "信用卡非正常状态（冻结/销户），禁止消费"};
                const int64_t cardId = cr[0]["card_id"].as<int64_t>();

                auto av = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,2)) <= total_limit - used_limit) AS ok "
                    "FROM credit_card WHERE card_id = ?",
                    amount, cardId);
                if (av[0]["ok"].as<int>() == 0)
                    throw db::BizFail{err::kBalanceInsufficient, "信用卡可用额度不足"};

                co_await tr->execSqlCoro(
                    "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, "
                    "currency_code, card_id, merchant_id, status, counterparty_snapshot, remark, txn_time) "
                    "VALUES(?, ?, ?, 'CARD_PAY', ?, 'CNY', ?, ?, 'SUCCESS', ?, ?, NOW(3))",
                    txnPublic, txnNo, userId, amount, cardId, mId, mName,
                    remark.empty() ? std::optional<std::string>{} : std::optional<std::string>{remark});
                const auto tid = co_await tr->execSqlCoro(
                    "SELECT DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
                    "FROM `transaction` WHERE public_id = ?",
                    txnPublic);
                // D7：信用卡消费不产生账户流水，txn_id 此处无需使用

                auto occ = co_await tr->execSqlCoro(
                    "UPDATE credit_card SET used_limit = used_limit + CAST(? AS DECIMAL(18,2)) "
                    "WHERE card_id = ? AND total_limit - used_limit >= CAST(? AS DECIMAL(18,2))",
                    amount, cardId, amount);
                if (occ.affectedRows() != 1)
                    throw db::BizFail{err::kBalanceInsufficient, "信用卡可用额度不足（并发变动）"};
                auto after = co_await tr->execSqlCoro(
                    "SELECT total_limit - used_limit AS available FROM credit_card WHERE card_id = ?",
                    cardId);
                data["currency_code"] = "CNY";
                data["available_limit"] = after[0]["available"].as<std::string>();
                data["txn_time"] = tid[0]["t"].as<std::string>();
            }

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = channel == "DEBIT" ? "PAYMENT" : "CARD_PAY";
            e.objectType = "TRANSACTION";
            e.objectId = txnPublic;
            e.afterValue = amount + " -> " + mName;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            data["public_id"] = txnPublic;
            data["txn_no"] = txnNo;
            data["channel"] = channel;
            data["amount"] = amount;
            data["status"] = "SUCCESS";
            data["merchant_name"] = mName;
            co_return data;
        });
}

// =====================================================================
// 商户列表（用户侧仅 ACTIVE；分页 + category 筛选）
// =====================================================================
drogon::Task<HttpResponsePtr> listMerchants(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string category;
    try {
        pg = Paging::fromRequest(req);
        category = req->getParameter("category");
        if (category.size() > 32)
            co_return failAuto(err::kBadRequest, "分类筛选过长");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM merchant "
            "WHERE status = 'ACTIVE' AND (category = ? OR ? = '')",
            category, category);
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, merchant_name, category FROM merchant "
            "WHERE status = 'ACTIVE' AND (category = ? OR ? = '') "
            "ORDER BY merchant_id LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            category, category);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["merchant_name"] = row["merchant_name"].as<std::string>();
            item["category"] = row["category"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "merchant list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 限额查询（四类；缺行按 limit_config 默认展示，used 归零口径与 D9 一致）
// =====================================================================
drogon::Task<HttpResponsePtr> listLimits(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT c.txn_type, c.per_txn_max, c.daily_max, c.is_enabled, "
            "       COALESCE(u.per_txn_limit, c.per_txn_default) AS per_txn_limit, "
            "       COALESCE(u.daily_limit, c.daily_default) AS daily_limit, "
            "       CASE WHEN u.used_date = CURDATE() THEN u.used_amount ELSE 0 END AS used_today "
            "FROM limit_config c "
            "LEFT JOIN user_limit u ON u.user_id = ? AND u.txn_type = c.txn_type "
            "ORDER BY FIELD(c.txn_type, 'TRANSFER', 'PAYMENT', 'FX', 'CRYPTO_BUY')",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["per_txn_limit"] = row["per_txn_limit"].as<std::string>();
            item["daily_limit"] = row["daily_limit"].as<std::string>();
            item["per_txn_max"] = row["per_txn_max"].as<std::string>();
            item["daily_max"] = row["daily_max"].as<std::string>();
            item["used_today"] = row["used_today"].isNull()
                                     ? "0.00" : row["used_today"].as<std::string>();
            item["is_enabled"] = row["is_enabled"].as<int>() != 0;
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "limit list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 调整个人限额（FR-LIM-02：系统上限内 + 交易密码；留痕 limit_change_log）
// =====================================================================
drogon::Task<HttpResponsePtr> updateLimit(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string txnType, perTxn, daily, tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        txnType = validate::requireString(body, "txn_type", 2, 20, "交易类型");
        perTxn = validate::requireString(body, "per_txn_limit", 1, 20, "单笔限额");
        daily = validate::requireString(body, "daily_limit", 1, 20, "日累计限额");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        if (!isLimitType(txnType))
            co_return failAuto(err::kBadRequest, "交易类型取值不合法");
        if (!decimal::isPositiveAmount(perTxn) || !decimal::isPositiveAmount(daily))
            co_return failAuto(err::kAmountInvalid, "限额须为大于 0 的数字，最多两位小数");
        if (!allDigits(tradePwd))
            co_return failAuto(err::kBadRequest, "交易密码须为 6 位数字");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        try {
            co_await db::checkTradePwd(tr, userId, tradePwd);
            auto cfg = co_await tr->execSqlCoro(
                "SELECT per_txn_default, daily_default, per_txn_max, daily_max, is_enabled, "
                "       (CAST(? AS DECIMAL(18,2)) > per_txn_max) AS over_per, "
                "       (CAST(? AS DECIMAL(18,2)) > daily_max) AS over_daily, "
                "       (CAST(? AS DECIMAL(18,2)) > CAST(? AS DECIMAL(18,2))) AS per_gt_daily "
                "FROM limit_config WHERE txn_type = ? FOR UPDATE",
                perTxn, daily, perTxn, daily, txnType);
            if (cfg.empty())
                throw db::BizFail{err::kNotFound, "限额类型不存在"};
            if (cfg[0]["is_enabled"].as<int>() == 0)
                throw db::BizFail{err::kStatusInvalid, "该类交易已暂停，无法调整限额"};
            if (cfg[0]["over_per"].as<int>() != 0)
                throw db::BizFail{err::kLimitExceeded,
                                  "单笔限额不得超过系统上限 " +
                                      cfg[0]["per_txn_max"].as<std::string>() + " 元"};
            if (cfg[0]["over_daily"].as<int>() != 0)
                throw db::BizFail{err::kLimitExceeded,
                                  "日累计限额不得超过系统上限 " +
                                      cfg[0]["daily_max"].as<std::string>() + " 元"};
            if (cfg[0]["per_gt_daily"].as<int>() != 0)
                throw db::BizFail{err::kBadRequest, "单笔限额不得大于日累计限额"};

            // 缺行惰性建（默认快照）后读取旧值 → 更新 → 留痕（同一事务）
            co_await tr->execSqlCoro(
                "INSERT IGNORE INTO user_limit(user_id, txn_type, per_txn_limit, daily_limit, used_amount, used_date) "
                "SELECT ?, ?, per_txn_default, daily_default, 0, CURDATE() "
                "FROM limit_config WHERE txn_type = ?",
                userId, txnType, txnType);
            auto old = co_await tr->execSqlCoro(
                "SELECT per_txn_limit, daily_limit FROM user_limit "
                "WHERE user_id = ? AND txn_type = ? FOR UPDATE",
                userId, txnType);
            const std::string oldPer = old[0]["per_txn_limit"].as<std::string>();
            const std::string oldDaily = old[0]["daily_limit"].as<std::string>();
            co_await tr->execSqlCoro(
                "UPDATE user_limit SET per_txn_limit = CAST(? AS DECIMAL(18,2)), "
                "daily_limit = CAST(? AS DECIMAL(18,2)) WHERE user_id = ? AND txn_type = ?",
                perTxn, daily, userId, txnType);
            co_await tr->execSqlCoro(
                "INSERT INTO limit_change_log(user_id, txn_type, old_per_txn, old_daily, "
                "new_per_txn, new_daily, changed_by, change_reason) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, '用户自助调整')",
                userId, txnType, oldPer, oldDaily, perTxn, daily, userId);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "LIMIT_CHANGE";
            e.objectType = "USER_LIMIT";
            e.objectId = txnType;
            e.beforeValue = oldPer + "/" + oldDaily;
            e.afterValue = perTxn + "/" + daily;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);
            const bool committed = co_await db::commit(std::move(tr));
            if (!committed)
                co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
            Json::Value data;
            data["txn_type"] = txnType;
            data["per_txn_limit"] = perTxn;
            data["daily_limit"] = daily;
            co_return ok(data);
        }
        catch (const db::BizFail& f) {
            tr->rollback();
            co_return failAuto(f.code, f.msg);
        }
        catch (const drogon::orm::DrogonDbException& e) {
            tr->rollback();
            LOG_ERROR << "limit update db error: " << e.base().what();
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        }
        catch (const std::runtime_error& e) {
            tr->rollback();
            LOG_ERROR << "limit update error: " << e.what();
            co_return failAuto(err::kInternalError, "服务器内部错误");
        }
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "limit update txn error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 限额使用统计（今日已用/剩余；日口径 BR-GEN-02 00:00，惰性重置同源）
// =====================================================================
drogon::Task<HttpResponsePtr> limitUsage(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT c.txn_type, "
            "       COALESCE(u.daily_limit, c.daily_default) AS daily_limit, "
            "       CASE WHEN u.used_date = CURDATE() THEN u.used_amount ELSE 0 END AS used_today, "
            "       COALESCE(u.daily_limit, c.daily_default) "
            "         - CASE WHEN u.used_date = CURDATE() THEN u.used_amount ELSE 0 END AS remaining "
            "FROM limit_config c "
            "LEFT JOIN user_limit u ON u.user_id = ? AND u.txn_type = c.txn_type "
            "ORDER BY FIELD(c.txn_type, 'TRANSFER', 'PAYMENT', 'FX', 'CRYPTO_BUY')",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["daily_limit"] = row["daily_limit"].as<std::string>();
            item["used_today"] = row["used_today"].isNull()
                                     ? "0.00" : row["used_today"].as<std::string>();
            item["remaining_today"] = row["remaining"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        auto d = co_await db->execSqlCoro("SELECT DATE_FORMAT(CURDATE(), '%Y-%m-%d') AS d");
        data["date"] = d[0]["d"].as<std::string>();
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "limit usage db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理端：商户 CRUD（新增/修改/停用；不物理删除 BR-GEN-05）
// =====================================================================
drogon::Task<HttpResponsePtr> adminMerchants(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string keyword, status;
    try {
        pg = Paging::fromRequest(req);
        keyword = req->getParameter("keyword");
        if (keyword.size() > 64)
            co_return failAuto(err::kBadRequest, "关键字过长");
        status = validate::queryEnum(req, "status", {"ACTIVE", "DISABLED"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        const std::string like = "%" + keyword + "%";
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM merchant "
            "WHERE (merchant_name LIKE ? OR ? = '%%') AND (status = ? OR ? = '')",
            like, keyword, status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, merchant_name, category, status, "
            "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM merchant "
            "WHERE (merchant_name LIKE ? OR ? = '%%') AND (status = ? OR ? = '') "
            "ORDER BY merchant_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            like, keyword, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["merchant_name"] = row["merchant_name"].as<std::string>();
            item["category"] = row["category"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["created_at"] = row["created_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin merchant list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> createMerchant(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, category;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::requireString(body, "merchant_name", 1, 64, "商户名称");
        category = validate::requireString(body, "category", 1, 32, "商户分类");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto dup = co_await tr->execSqlCoro(
            "SELECT merchant_id FROM merchant WHERE merchant_name = ?", name);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "同名商户已存在");
        }
        const std::string publicId = crypto::uuidV4();
        co_await tr->execSqlCoro(
            "INSERT INTO merchant(public_id, merchant_name, category, status) "
            "VALUES(?, ?, ?, 'ACTIVE')",
            publicId, name, category);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "MERCHANT_CREATE";
        e.objectType = "MERCHANT";
        e.objectId = publicId;
        e.afterValue = name + "/" + category;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["public_id"] = publicId;
        data["status"] = "ACTIVE";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "merchant create db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateMerchant(const drogon::HttpRequestPtr& req,
                                             const std::string& publicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, category, status;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::optionalString(body, "merchant_name", 64, "商户名称");
        category = validate::optionalString(body, "category", 32, "商户分类");
        if (body.isMember("status") && !body["status"].isNull())
            status = validate::requireEnum(body, "status", {"ACTIVE", "DISABLED"}, "状态");
        if (name.empty() && category.empty() && status.empty())
            co_return failAuto(err::kBadRequest, "至少提供一项要修改的内容");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT merchant_id, merchant_name, category, status FROM merchant "
            "WHERE public_id = ? FOR UPDATE",
            publicId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "商户不存在");
        }
        const std::string oldName = r[0]["merchant_name"].as<std::string>();
        const std::string oldCat = r[0]["category"].as<std::string>();
        const std::string oldStatus = r[0]["status"].as<std::string>();
        if (!name.empty() && name != oldName) {
            auto dup = co_await tr->execSqlCoro(
                "SELECT merchant_id FROM merchant WHERE merchant_name = ? AND public_id <> ?",
                name, publicId);
            if (!dup.empty()) {
                tr->rollback();
                co_return failAuto(err::kConflict, "同名商户已存在");
            }
        }
        co_await tr->execSqlCoro(
            "UPDATE merchant SET "
            "merchant_name = CASE WHEN ? = '' THEN merchant_name ELSE ? END, "
            "category = CASE WHEN ? = '' THEN category ELSE ? END, "
            "status = CASE WHEN ? = '' THEN status ELSE ? END "
            "WHERE public_id = ?",
            name, name, category, category, status, status, publicId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "MERCHANT_UPDATE";
        e.objectType = "MERCHANT";
        e.objectId = publicId;
        e.beforeValue = oldName + "/" + oldCat + "/" + oldStatus;
        e.afterValue = (name.empty() ? oldName : name) + "/" +
                       (category.empty() ? oldCat : category) + "/" +
                       (status.empty() ? oldStatus : status);
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["public_id"] = publicId;
        data["status"] = status.empty() ? oldStatus : status;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "merchant update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理端：限额配置（FR-LIM-03；改动写审计；默认值只影响新建限额行）
// =====================================================================
drogon::Task<HttpResponsePtr> adminLimits(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT txn_type, per_txn_default, per_txn_max, daily_default, daily_max, is_enabled, "
            "       DATE_FORMAT(updated_at, '%Y-%m-%d %H:%i:%s') AS updated_at "
            "FROM limit_config "
            "ORDER BY FIELD(txn_type, 'TRANSFER', 'PAYMENT', 'FX', 'CRYPTO_BUY')");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["per_txn_default"] = row["per_txn_default"].as<std::string>();
            item["per_txn_max"] = row["per_txn_max"].as<std::string>();
            item["daily_default"] = row["daily_default"].as<std::string>();
            item["daily_max"] = row["daily_max"].as<std::string>();
            item["is_enabled"] = row["is_enabled"].as<int>() != 0;
            item["updated_at"] = row["updated_at"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin limit list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateLimitConfig(const drogon::HttpRequestPtr& req,
                                                const std::string& txnType)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    if (!isLimitType(txnType))
        co_return failAuto(err::kBadRequest, "交易类型取值不合法");
    std::string perDefault, perMax, dailyDefault, dailyMax;
    bool hasEnabled = false;
    bool enabled = true;
    try {
        const auto& body = validate::jsonObject(req);
        perDefault = validate::optionalString(body, "per_txn_default", 20, "单笔默认值");
        perMax = validate::optionalString(body, "per_txn_max", 20, "单笔上限");
        dailyDefault = validate::optionalString(body, "daily_default", 20, "日累计默认值");
        dailyMax = validate::optionalString(body, "daily_max", 20, "日累计上限");
        for (const auto* v : {&perDefault, &perMax, &dailyDefault, &dailyMax})
            if (!v->empty() && !decimal::isPositiveAmount(*v))
                co_return failAuto(err::kAmountInvalid, "限额须为大于 0 的数字，最多两位小数");
        if (body.isMember("is_enabled") && !body["is_enabled"].isNull()) {
            if (!body["is_enabled"].isBool())
                co_return failAuto(err::kBadRequest, "启用状态须为布尔值");
            hasEnabled = true;
            enabled = body["is_enabled"].asBool();
        }
        if (perDefault.empty() && perMax.empty() && dailyDefault.empty() &&
            dailyMax.empty() && !hasEnabled)
            co_return failAuto(err::kBadRequest, "至少提供一项要修改的内容");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT per_txn_default, per_txn_max, daily_default, daily_max, is_enabled "
            "FROM limit_config WHERE txn_type = ? FOR UPDATE",
            txnType);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "限额类型不存在");
        }
        const std::string nPerDef = perDefault.empty() ? r[0]["per_txn_default"].as<std::string>() : perDefault;
        const std::string nPerMax = perMax.empty() ? r[0]["per_txn_max"].as<std::string>() : perMax;
        const std::string nDayDef = dailyDefault.empty() ? r[0]["daily_default"].as<std::string>() : dailyDefault;
        const std::string nDayMax = dailyMax.empty() ? r[0]["daily_max"].as<std::string>() : dailyMax;
        // CHECK 约束同源校验（chk_limit_config_1..4），先于 UPDATE 给可理解文案
        auto chk = co_await tr->execSqlCoro(
            "SELECT (CAST(? AS DECIMAL(18,2)) > CAST(? AS DECIMAL(18,2))) AS bad_per, "
            "       (CAST(? AS DECIMAL(18,2)) < CAST(? AS DECIMAL(18,2))) AS bad_daily_def, "
            "       (CAST(? AS DECIMAL(18,2)) < CAST(? AS DECIMAL(18,2))) AS bad_daily_max",
            nPerDef, nPerMax, nDayDef, nPerDef, nDayMax, nDayDef);
        if (chk[0]["bad_per"].as<int>() != 0 ||
            chk[0]["bad_daily_def"].as<int>() != 0 ||
            chk[0]["bad_daily_max"].as<int>() != 0) {
            tr->rollback();
            co_return failAuto(err::kBadRequest,
                               "须满足：单笔默认 ≤ 单笔上限，单笔默认 ≤ 日默认 ≤ 日上限");
        }
        const std::string before = r[0]["per_txn_default"].as<std::string>() + "/" +
                                   r[0]["per_txn_max"].as<std::string>() + "/" +
                                   r[0]["daily_default"].as<std::string>() + "/" +
                                   r[0]["daily_max"].as<std::string>() + "/" +
                                   (r[0]["is_enabled"].as<int>() ? "1" : "0");
        co_await tr->execSqlCoro(
            "UPDATE limit_config SET per_txn_default = CAST(? AS DECIMAL(18,2)), "
            "per_txn_max = CAST(? AS DECIMAL(18,2)), daily_default = CAST(? AS DECIMAL(18,2)), "
            "daily_max = CAST(? AS DECIMAL(18,2)), "
            "is_enabled = CASE WHEN ? = '' THEN is_enabled ELSE ? END "
            "WHERE txn_type = ?",
            nPerDef, nPerMax, nDayDef, nDayMax,
            hasEnabled ? (enabled ? "1" : "0") : "",
            hasEnabled ? (enabled ? 1 : 0) : 0,
            txnType);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "LIMIT_CONFIG_UPDATE";
        e.objectType = "LIMIT_CONFIG";
        e.objectId = txnType;
        e.beforeValue = before;
        e.afterValue = nPerDef + "/" + nPerMax + "/" + nDayDef + "/" + nDayMax + "/" +
                       (hasEnabled ? (enabled ? "1" : "0")
                                   : (r[0]["is_enabled"].as<int>() ? "1" : "0"));
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["txn_type"] = txnType;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "limit config update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::payment