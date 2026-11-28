#include "services/FxService.h"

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

#include <drogon/HttpClient.h>

#include <map>
#include <regex>

namespace bank::fx {

using drogon::HttpResponsePtr;
using drogon::orm::Transaction;

namespace {

bool allDigits(const std::string& s)
{
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return !s.empty();
}

std::string digestOf(const Json::Value& canon)
{
    Json::FastWriter w;
    return crypto::sha256Hex(w.write(canon));
}

std::string attrStr(const drogon::HttpRequestPtr& req, const char* key)
{
    return req->attributes()->get<std::string>(key);
}

// 演示币种（BR-FX：CNY↔USD/EUR/JPY/GBP/HKD；P1 简化版不做外币间直兑）
const std::map<std::string, std::string>& cnNameToCode()
{
    static const std::map<std::string, std::string> m = {
        {"美元", "USD"}, {"欧元", "EUR"}, {"日元", "JPY"},
        {"英镑", "GBP"}, {"港币", "HKD"},
    };
    return m;
}

bool isForexCcy(const std::string& c)
{
    return c == "USD" || c == "EUR" || c == "JPY" || c == "GBP" || c == "HKD";
}

// 目标币种小数位（currency 维表 decimal_places；JPY=0，BR-FX-05/D11）
drogon::Task<int> ccyScale(const std::shared_ptr<Transaction>& tr, const std::string& ccy)
{
    auto r = co_await tr->execSqlCoro(
        "SELECT decimal_places FROM currency WHERE currency_code = ?", ccy);
    co_return r.empty() ? 2 : r[0]["decimal_places"].as<int>();
}

struct ActiveBatch {
    int64_t batchId = 0;
    std::string sourceType;
    std::string publishedAt;
    int quoteUnit = 100;
    bool fresh = false;
};

// 最新 active 批次 + 有效期判定（BR-FX-06，CP10 用户拍板改口径：
// 「只要是今日的都视为有效」——published_at 落在数据库当日 [CURDATE(), 明日)
// 即 fresh，替代原 fx_rate_ttl 60 分钟滑动窗。中行夜间不发新批，原口径导致
// 当日牌价晚间被误判过期、无法报价；当日口径与源端「按日发布」节奏一致。
// 半开区间谓词不包裹 DATE()，保持 sargable（CP8 索引优化口径）。
// fx_rate_ttl 参数保留但不再参与判定（system_config 标注固定，报告登记口径变更）。
drogon::Task<ActiveBatch> latestActive(const drogon::orm::DbClientPtr& db)
{
    ActiveBatch b;
    auto r = co_await db->execSqlCoro(
        "SELECT batch_id, source_type, quote_unit, "
        "       DATE_FORMAT(published_at, '%Y-%m-%d %H:%i:%s') AS published_at, "
        "       (published_at >= CURDATE() "
        "         AND published_at < CURDATE() + INTERVAL 1 DAY) AS fresh "
        "FROM fx_rate_batch WHERE status = 'active' "
        "ORDER BY published_at DESC LIMIT 1");
    if (!r.empty()) {
        b.batchId = r[0]["batch_id"].as<int64_t>();
        b.sourceType = r[0]["source_type"].as<std::string>();
        b.publishedAt = r[0]["published_at"].as<std::string>();
        b.quoteUnit = r[0]["quote_unit"].as<int>();
        b.fresh = r[0]["fresh"].as<int>() != 0;
    }
    co_return b;
}

}  // namespace

// =====================================================================
// 牌价查询（用户侧；最新 active 批次明细 + 来源/时间/单位/过期标识 FR-FX-01）
// =====================================================================
drogon::Task<HttpResponsePtr> rates(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        const auto b = co_await latestActive(db);
        Json::Value data;
        if (b.batchId == 0) {
            data["batch"] = Json::Value();
            data["expired"] = true;
            data["list"] = Json::Value(Json::arrayValue);
            co_return ok(data);
        }
        auto items = co_await db->execSqlCoro(
            "SELECT i.currency_code, i.currency_cn_name, i.spot_buy, i.spot_sell, "
            "       i.boc_conversion, i.norm_spot_buy, i.norm_spot_sell, i.norm_conversion "
            "FROM fx_rate_item i WHERE i.batch_id = ? "
            "AND i.currency_code IN ('USD','EUR','JPY','GBP','HKD') "
            "ORDER BY FIELD(i.currency_code,'USD','EUR','JPY','GBP','HKD')",
            b.batchId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : items) {
            Json::Value item;
            item["currency_code"] = row["currency_code"].as<std::string>();
            item["currency_cn_name"] = row["currency_cn_name"].as<std::string>();
            item["spot_buy"] = row["spot_buy"].isNull() ? Json::Value()
                                 : Json::Value(row["spot_buy"].as<std::string>());
            item["spot_sell"] = row["spot_sell"].isNull() ? Json::Value()
                                  : Json::Value(row["spot_sell"].as<std::string>());
            item["boc_conversion"] = row["boc_conversion"].isNull() ? Json::Value()
                                       : Json::Value(row["boc_conversion"].as<std::string>());
            item["norm_spot_buy"] = row["norm_spot_buy"].isNull() ? Json::Value()
                                      : Json::Value(row["norm_spot_buy"].as<std::string>());
            item["norm_spot_sell"] = row["norm_spot_sell"].isNull() ? Json::Value()
                                       : Json::Value(row["norm_spot_sell"].as<std::string>());
            list.append(item);
        }
        Json::Value batch;
        batch["source_type"] = b.sourceType;
        batch["published_at"] = b.publishedAt;
        batch["quote_unit"] = b.quoteUnit;
        batch["source_name"] = b.sourceType == "auto_boc" ? "中国银行外汇牌价" : "管理员发布";
        data["batch"] = batch;
        data["expired"] = !b.fresh;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx rates db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 报价（FR-FX-03：购汇用现汇卖出价 / 结汇用现汇买入价；60s 有效期后端判定；
// 行情过期暂停新报价 BR-FX-06；报价即快照，成交不重算 BR-FX-04）
// =====================================================================
drogon::Task<HttpResponsePtr> quote(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    std::string direction, fromCcy, toCcy, fromAmount;
    try {
        const auto& body = validate::jsonObject(req);
        direction = validate::requireEnum(body, "direction",
                                          {"BUY_FOREX", "SELL_FOREX"}, "兑换方向");
        fromCcy = validate::requireString(body, "from_currency", 3, 3, "转出币种");
        toCcy = validate::requireString(body, "to_currency", 3, 3, "目标币种");
        fromAmount = validate::requireString(body, "from_amount", 1, 20, "转出金额");
        if (!decimal::isPositiveAmount(fromAmount))
            co_return failAuto(err::kAmountInvalid, "金额须为大于 0 的数字，最多两位小数");
        // P1 简化：仅 CNY↔外币（外币间直兑为 P2 扩展，明确拒绝）
        const bool buyOk = direction == "BUY_FOREX" && fromCcy == "CNY" && isForexCcy(toCcy);
        const bool sellOk = direction == "SELL_FOREX" && isForexCcy(fromCcy) && toCcy == "CNY";
        if (!buyOk && !sellOk)
            co_return failAuto(err::kBadRequest,
                               "仅支持人民币与外币间兑换（购汇 CNY→外币 / 结汇 外币→CNY）");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        const int quoteTtl = co_await ConfigService::instance().getInt("fx_quote_ttl", 60);
        const auto b = co_await latestActive(db);
        if (b.batchId == 0)
            co_return failAuto(err::kQuoteExpired, "当前无有效牌价，请联系管理员发布");
        if (!b.fresh)
            co_return failAuto(err::kQuoteExpired,
                               "牌价非当日发布（仅当日牌价有效），请联系管理员采集或发布");
        const std::string forex = direction == "BUY_FOREX" ? toCcy : fromCcy;
        const std::string rateCol = direction == "BUY_FOREX" ? "norm_spot_sell" : "norm_spot_buy";
        const std::string rateType = direction == "BUY_FOREX" ? "SPOT_SELL" : "SPOT_BUY";
        auto ir = co_await db->execSqlCoro(
            "SELECT " + rateCol + " AS rate FROM fx_rate_item "
            "WHERE batch_id = ? AND currency_code = ?",
            b.batchId, forex);
        if (ir.empty() || ir[0]["rate"].isNull())
            co_return failAuto(err::kQuoteExpired, "该币种暂无有效牌价");
        const std::string rate = ir[0]["rate"].as<std::string>();

        // 预计到账：购汇 = CNY/卖出价；结汇 = 外币×买入价（归一化后 1 单位口径）
        // 目标精度：JPY 0 位，其余 2 位（BR-FX-05）；ROUND 于 SQL DECIMAL
        auto tr0 = co_await db->newTransactionCoro();
        const int toScale = co_await ccyScale(tr0, toCcy);
        auto calc = co_await tr0->execSqlCoro(
            direction == "BUY_FOREX"
                ? "SELECT ROUND(CAST(? AS DECIMAL(18,2)) / CAST(? AS DECIMAL(18,8)), ?) AS est"
                : "SELECT ROUND(CAST(? AS DECIMAL(18,2)) * CAST(? AS DECIMAL(18,8)), ?) AS est",
            fromAmount, rate, toScale);
        const std::string est = calc[0]["est"].as<std::string>();
        if (decimal::isZero(est)) {
            tr0->rollback();
            co_return failAuto(err::kAmountInvalid, "金额过小，折算后为零");
        }
        const std::string quotePublic = crypto::uuidV4();
        co_await tr0->execSqlCoro(
            "INSERT INTO fx_quote(public_id, user_id, direction, from_currency, to_currency, "
            "from_amount, to_amount_estimated, rate, rate_type, batch_id, expires_at, status) "
            "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, DATE_ADD(NOW(3), INTERVAL ? SECOND), 'ACTIVE')",
            quotePublic, userId, direction, fromCcy, toCcy,
            fromAmount, est, rate, rateType, b.batchId, quoteTtl);
        const bool committed = co_await db::commit(std::move(tr0));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["quote_id"] = quotePublic;
        data["direction"] = direction;
        data["from_currency"] = fromCcy;
        data["to_currency"] = toCcy;
        data["from_amount"] = fromAmount;
        data["to_amount_estimated"] = est;
        data["rate"] = rate;
        data["rate_type"] = rateType;
        data["fee"] = "0.00";
        data["expires_in"] = quoteTtl;
        data["batch_source"] = b.sourceType;
        data["batch_published_at"] = b.publishedAt;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx quote db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 兑换成交（FR-FX-04：报价未过期后端再校验；同一事务两侧账户+订单+双流水；
// 汇率快照不重算；JPY 0 位舍入差额入 rounding_diff；CNY 等值计限额 BR-FX-08）
// =====================================================================
drogon::Task<HttpResponsePtr> order(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string quoteId, tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        quoteId = validate::requireString(body, "quote_id", 36, 36, "报价");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        if (!allDigits(tradePwd))
            co_return failAuto(err::kBadRequest, "交易密码须为 6 位数字");
        if (idemKey.empty())
            co_return failAuto(err::kBadRequest, "缺少幂等键 Idempotency-Key");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    Json::Value canon;
    canon["quote_id"] = quoteId;
    canon["trade_password"] = tradePwd;
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/fx/orders", idemKey, digest, "fx-order",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            // 报价归属 + 行锁 + 状态/过期后端校验（BR-FX-03：不能只靠前端倒计时）
            auto qr = co_await tr->execSqlCoro(
                "SELECT quote_id, direction, from_currency, to_currency, from_amount, "
                "       to_amount_estimated, rate, rate_type, batch_id, status, "
                "       (expires_at > NOW(3)) AS alive "
                "FROM fx_quote WHERE public_id = ? AND user_id = ? FOR UPDATE",
                quoteId, userId);
            if (qr.empty())
                throw db::BizFail{err::kForbidden, "报价不存在或不属于本人"};
            const auto q = qr[0];
            const std::string qStatus = q["status"].as<std::string>();
            if (qStatus == "USED")
                throw db::BizFail{err::kConflict, "该报价已成交，一次报价最多成交一次"};
            if (qStatus != "ACTIVE" || q["alive"].as<int>() == 0) {
                co_await tr->execSqlCoro(
                    "UPDATE fx_quote SET status = 'EXPIRED' "
                    "WHERE quote_id = ? AND status = 'ACTIVE'",
                    q["quote_id"].as<int64_t>());
                throw db::BizFail{err::kQuoteExpired, "报价已过期，请重新获取报价"};
            }
            const int64_t quoteInternal = q["quote_id"].as<int64_t>();
            const std::string direction = q["direction"].as<std::string>();
            const std::string fromCcy = q["from_currency"].as<std::string>();
            const std::string toCcy = q["to_currency"].as<std::string>();
            const std::string fromAmount = q["from_amount"].as<std::string>();
            const std::string rate = q["rate"].as<std::string>();
            const int64_t batchId = q["batch_id"].as<int64_t>();

            // 两侧账户：同一用户、币种匹配、ACTIVE（BR-FX-09）
            auto fa = co_await tr->execSqlCoro(
                "SELECT account_id FROM bank_account "
                "WHERE user_id = ? AND currency_code = ? AND status = 'ACTIVE'",
                userId, fromCcy);
            if (fa.empty())
                throw db::BizFail{err::kStatusInvalid,
                                  "无正常状态的 " + fromCcy + " 账户，请先开户"};
            auto ta = co_await tr->execSqlCoro(
                "SELECT account_id FROM bank_account "
                "WHERE user_id = ? AND currency_code = ? AND status = 'ACTIVE'",
                userId, toCcy);
            if (ta.empty())
                throw db::BizFail{err::kStatusInvalid,
                                  "无正常状态的 " + toCcy + " 账户，请先开户"};
            const int64_t fromId = fa[0]["account_id"].as<int64_t>();
            const int64_t toId = ta[0]["account_id"].as<int64_t>();

            // 固定锁序（BR-GEN-12）
            const auto locks = co_await db::lockAccountsForUpdate(tr, {fromId, toId});
            if (locks.size() != 2)
                throw db::BizFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
            for (const auto& row : locks)
                if (row["status"].as<std::string>() != "ACTIVE")
                    throw db::BizFail{err::kStatusInvalid, "账户非正常状态，禁止兑换"};

            co_await db::checkTradePwd(tr, userId, tradePwd);

            auto bal = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) <= balance - frozen_amount) AS ok "
                "FROM bank_account WHERE account_id = ?",
                fromAmount, fromId);
            if (bal[0]["ok"].as<int>() == 0)
                throw db::BizFail{err::kBalanceInsufficient, "可用余额不足"};

            // 成交金额按快照汇率重算到目标精度（与报价同口径；JPY 0 位）。
            // 舍入差额（目标币种口径，ROUND 到 2 位入表，CHECK>=0）：
            //   diff = |理论到账 − 实际到账|（JPY 0 位成交时差可达 0.5 JPY）
            const int toScale = co_await ccyScale(tr, toCcy);
            auto calc = co_await tr->execSqlCoro(
                direction == "BUY_FOREX"
                    ? "SELECT ROUND(CAST(? AS DECIMAL(18,2)) / CAST(? AS DECIMAL(18,8)), ?) AS to_amount, "
                      "       ROUND(ABS(CAST(? AS DECIMAL(18,2)) / CAST(? AS DECIMAL(18,8)) "
                      "         - ROUND(CAST(? AS DECIMAL(18,2)) / CAST(? AS DECIMAL(18,8)), ?)), 2) AS diff"
                    : "SELECT ROUND(CAST(? AS DECIMAL(18,2)) * CAST(? AS DECIMAL(18,8)), ?) AS to_amount, "
                      "       ROUND(ABS(CAST(? AS DECIMAL(18,2)) * CAST(? AS DECIMAL(18,8)) "
                      "         - ROUND(CAST(? AS DECIMAL(18,2)) * CAST(? AS DECIMAL(18,8)), ?)), 2) AS diff",
                fromAmount, rate, toScale, fromAmount, rate, fromAmount, rate, toScale,
                fromAmount, rate, toScale, fromAmount, rate, fromAmount, rate, toScale);
            const std::string toAmount = calc[0]["to_amount"].as<std::string>();
            const std::string roundingDiff = calc[0]["diff"].as<std::string>();
            if (decimal::isZero(toAmount))
                throw db::BizFail{err::kAmountInvalid, "折算金额为零，无法成交"};

            // CNY 等值（BR-FX-08 限额口径）：购汇=from_amount；结汇=to_amount
            const std::string cnyEq = direction == "BUY_FOREX" ? fromAmount : toAmount;
            bool overPer = false, overDaily = false;
            const int lc = co_await db::checkLimit(tr, userId, "FX", cnyEq, overPer, overDaily);
            if (lc == err::kStatusInvalid)
                throw db::BizFail{err::kStatusInvalid, "外汇服务已暂停，请联系管理员"};
            if (overPer)
                throw db::BizFail{err::kLimitExceeded, "超过单笔外汇限额（人民币等值）"};
            if (overDaily)
                throw db::BizFail{err::kLimitExceeded, "超过日累计外汇限额（人民币等值）"};

            // 交易主记录（FX_EXCHANGE，金额=CNY 等值，币种 CNY；两侧流水各自币种）
            const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
            const std::string txnPublic = crypto::uuidV4();
            const std::string orderNo = co_await numbers::bizNo(tr, "FX", "seq_fx", 8);
            const std::string orderPublic = crypto::uuidV4();
            co_await tr->execSqlCoro(
                "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, "
                "currency_code, status, biz_order_no, counterparty_snapshot, remark, txn_time) "
                "VALUES(?, ?, ?, 'FX_EXCHANGE', ?, 'CNY', 'SUCCESS', ?, ?, '外汇兑换', NOW(3))",
                txnPublic, txnNo, userId, cnyEq, orderNo,
                fromCcy + "→" + toCcy);
            const auto tid = co_await tr->execSqlCoro(
                "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
                "FROM `transaction` WHERE public_id = ?",
                txnPublic);
            const int64_t txnId = tid[0]["txn_id"].as<int64_t>();

            co_await tr->execSqlCoro(
                "INSERT INTO fx_order(public_id, order_no, user_id, quote_id, batch_id, "
                "from_account_id, to_account_id, from_currency, to_currency, from_amount, "
                "to_amount, rate_snapshot, rounding_diff, cny_equivalent, txn_id, status) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'SUCCESS')",
                orderPublic, orderNo, userId, quoteInternal, batchId,
                fromId, toId, fromCcy, toCcy, fromAmount, toAmount, rate,
                roundingDiff, cnyEq, txnId);

            if (!co_await db::debitAccount(tr, fromId, fromAmount))
                throw db::BizFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
            if (!co_await db::creditAccount(tr, toId, toAmount))
                throw db::BizFail{err::kInternalError, "入账失败"};
            const std::string balFrom = co_await db::balanceOf(tr, fromId);
            const std::string balTo = co_await db::balanceOf(tr, toId);
            co_await db::insertFlow(tr, fromId, txnId, "DEBIT", fromAmount, fromCcy, balFrom);
            co_await db::insertFlow(tr, toId, txnId, "CREDIT", toAmount, toCcy, balTo);
            co_await db::accrueLimit(tr, userId, "FX", cnyEq);
            co_await tr->execSqlCoro(
                "UPDATE fx_quote SET status = 'USED' WHERE quote_id = ?", quoteInternal);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "FX_EXCHANGE";
            e.objectType = "FX_ORDER";
            e.objectId = orderPublic;
            e.afterValue = fromAmount + " " + fromCcy + " -> " + toAmount + " " + toCcy +
                           " @" + rate;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            Json::Value data;
            data["public_id"] = orderPublic;
            data["order_no"] = orderNo;
            data["txn_no"] = txnNo;
            data["direction"] = direction;
            data["from_currency"] = fromCcy;
            data["to_currency"] = toCcy;
            data["from_amount"] = fromAmount;
            data["to_amount"] = toAmount;
            data["rate_snapshot"] = rate;
            data["rounding_diff"] = roundingDiff;
            data["cny_equivalent"] = cnyEq;
            data["fee"] = "0.00";
            data["status"] = "SUCCESS";
            data["balance_after"] = balFrom;
            data["to_balance_after"] = balTo;
            data["txn_time"] = tid[0]["t"].as<std::string>();
            co_return data;
        });
}

// =====================================================================
// 兑换记录（分页 + direction/currency 筛选）
// =====================================================================
drogon::Task<HttpResponsePtr> listOrders(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string direction;
    try {
        pg = Paging::fromRequest(req);
        direction = validate::queryEnum(req, "direction",
                                        {"BUY_FOREX", "SELL_FOREX"}, "方向筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM fx_order o JOIN fx_quote q ON q.quote_id = o.quote_id "
            "WHERE o.user_id = ? AND (q.direction = ? OR ? = '')",
            userId, direction, direction);
        auto rows = co_await db->execSqlCoro(
            "SELECT o.public_id, o.order_no, q.direction, o.from_currency, o.to_currency, "
            "       o.from_amount, o.to_amount, o.rate_snapshot, o.rounding_diff, "
            "       o.cny_equivalent, o.status, "
            "       DATE_FORMAT(o.created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM fx_order o JOIN fx_quote q ON q.quote_id = o.quote_id "
            "WHERE o.user_id = ? AND (q.direction = ? OR ? = '') "
            "ORDER BY o.order_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, direction, direction);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["order_no"] = row["order_no"].as<std::string>();
            item["direction"] = row["direction"].as<std::string>();
            item["from_currency"] = row["from_currency"].as<std::string>();
            item["to_currency"] = row["to_currency"].as<std::string>();
            item["from_amount"] = row["from_amount"].as<std::string>();
            item["to_amount"] = row["to_amount"].as<std::string>();
            item["rate_snapshot"] = row["rate_snapshot"].as<std::string>();
            item["rounding_diff"] = row["rounding_diff"].as<std::string>();
            item["cny_equivalent"] = row["cny_equivalent"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["created_at"] = row["created_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx orders db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 采集器（10.7：HTTP 在事务外；解析中行 HTML → 短事务落库；
// UNIQUE(source_type,published_at) 幂等去重；波动>阈值 need_confirm 不自动激活）
// =====================================================================
drogon::Task<CollectResult> collectBoc()
{
    // 1) 事务外抓取
    std::string html;
    try {
        auto client = drogon::HttpClient::newHttpClient("https://www.boc.cn");
        auto req = drogon::HttpRequest::newHttpRequest();
        req->setMethod(drogon::Get);
        req->setPath("/sourcedb/whpj/");
        req->addHeader("User-Agent", "Mozilla/5.0 (IndBank course demo)");
        auto resp = co_await client->sendRequestCoro(req, 15.0);
        if (!resp || resp->statusCode() != drogon::k200OK) {
            LOG_WARN << "fx collect boc http status != 200";
            co_return CollectResult{"", "fetch_failed", ""};
        }
        html = std::string(resp->body());
    }
    catch (const std::exception& e) {
        LOG_WARN << "fx collect boc fetch failed: " << e.what();
        co_return CollectResult{"", "fetch_failed", ""};
    }

    // 2) 解析（预研锚点：<tr data-currency='中文名'> 8 列；第 7 列发布日期时间）
    struct Row {
        std::string code, cnName, spotBuy, cashBuy, spotSell, cashSell, conversion, published;
    };
    std::vector<Row> rows;
    std::string batchPublished;
    const std::regex trRe("<tr data-currency='([^']+)'>([\\s\\S]*?)</tr>");
    const std::regex tdRe("<td[^>]*>([\\s\\S]*?)</td>");
    auto strip = [](std::string s) {
        s.erase(0, s.find_first_not_of(" \t\r\n"));
        s.erase(s.find_last_not_of(" \t\r\n") + 1);
        return s;
    };
    for (std::sregex_iterator it(html.begin(), html.end(), trRe), end; it != end; ++it) {
        const std::string cnName = (*it)[1].str();
        auto mapIt = cnNameToCode().find(cnName);
        if (mapIt == cnNameToCode().end()) continue;  // 只落演示 5 币种
        const std::string inner = (*it)[2].str();
        std::vector<std::string> tds;
        for (std::sregex_iterator t(inner.begin(), inner.end(), tdRe), te; t != te; ++t)
            tds.push_back(strip((*t)[1].str()));
        if (tds.size() < 7) continue;
        Row r;
        r.code = mapIt->second;
        r.cnName = cnName;
        r.spotBuy = tds[1];
        r.cashBuy = tds[2];
        r.spotSell = tds[3];
        r.cashSell = tds[4];
        r.conversion = tds[5];
        r.published = tds[6];
        if (r.published.size() < 19) continue;
        if (batchPublished.empty()) batchPublished = r.published;
        rows.push_back(r);
    }
    if (rows.empty() || batchPublished.empty()) {
        LOG_WARN << "fx collect boc parse empty";
        co_return CollectResult{"", "parse_empty", ""};
    }

    // 3) 短事务落库（幂等：UK(source_type,published_at)）
    try {
        auto db = db::bankDb();
        auto dup = co_await db->execSqlCoro(
            "SELECT batch_id, status FROM fx_rate_batch "
            "WHERE source_type = 'auto_boc' AND published_at = ?",
            batchPublished);
        if (!dup.empty())
            // 同批次已采集（幂等跳过）。CP10：回传源端批次时间，让管理员
            // 区分「源端未发新批」与「抓取失败」（原先一律空串无法区分）。
            co_return CollectResult{"", "duplicate", batchPublished};

        const int threshold = co_await ConfigService::instance().getInt(
            "rate_volatility_threshold", 5);
        // 波动检查：与当前 active 批次 USD 中行折算价比较（BR-FX-07）
        bool needConfirm = false;
        std::string newUsdConv;
        for (const auto& r : rows)
            if (r.code == "USD") newUsdConv = r.conversion;
        auto prev = co_await db->execSqlCoro(
            "SELECT i.boc_conversion FROM fx_rate_item i "
            "JOIN fx_rate_batch b ON b.batch_id = i.batch_id "
            "WHERE b.status = 'active' AND i.currency_code = 'USD' "
            "ORDER BY b.published_at DESC LIMIT 1");
        if (!prev.empty() && !prev[0]["boc_conversion"].isNull() && !newUsdConv.empty()) {
            auto vol = co_await db->execSqlCoro(
                "SELECT (ABS(CAST(? AS DECIMAL(18,8)) - CAST(? AS DECIMAL(18,8))) "
                "        / CAST(? AS DECIMAL(18,8)) * 100 > ?) AS big",
                newUsdConv, prev[0]["boc_conversion"].as<std::string>(),
                prev[0]["boc_conversion"].as<std::string>(), threshold);
            needConfirm = vol[0]["big"].as<int>() != 0;
        }

        auto tr = co_await db->newTransactionCoro();
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO fx_rate_batch(source_id, source_type, published_at, collected_at, "
            "quote_unit, status, need_confirm, source_url, remark) "
            "VALUES(1, 'auto_boc', ?, NOW(3), 100, ?, ?, "
            "'https://www.boc.cn/sourcedb/whpj/', '自动采集（来源于中国银行）')",
            batchPublished, needConfirm ? "draft" : "active", needConfirm ? 1 : 0);
        const int64_t batchId = static_cast<int64_t>(ins.insertId());
        for (const auto& r : rows) {
            // 空价字段落 NULL（预研：部分币种无现汇价）
            auto numOrNull = [](const std::string& s) -> std::optional<std::string> {
                if (s.empty() || !decimal::isValid(s, 10, 8)) return std::nullopt;
                return s;
            };
            co_await tr->execSqlCoro(
                "INSERT INTO fx_rate_item(batch_id, currency_code, currency_cn_name, "
                "spot_buy, cash_buy, spot_sell, cash_sell, boc_conversion, "
                "norm_spot_buy, norm_spot_sell, norm_conversion) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, ?, "
                "CAST(? AS DECIMAL(18,8)) / 100, CAST(? AS DECIMAL(18,8)) / 100, "
                "CAST(? AS DECIMAL(18,8)) / 100)",
                batchId, r.code, r.cnName,
                numOrNull(r.spotBuy), numOrNull(r.cashBuy),
                numOrNull(r.spotSell), numOrNull(r.cashSell),
                numOrNull(r.conversion),
                numOrNull(r.spotBuy), numOrNull(r.spotSell), numOrNull(r.conversion));
        }
        if (!needConfirm) {
            // 新批激活，旧 active 全部 superseded（同一时刻仅一个 active）
            co_await tr->execSqlCoro(
                "UPDATE fx_rate_batch SET status = 'superseded' "
                "WHERE status = 'active' AND batch_id <> ?",
                batchId);
        }
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return CollectResult{"", "db_error", batchPublished};
        LOG_INFO << "fx collect boc batch " << batchId << " published " << batchPublished
                 << (needConfirm ? " NEED_CONFIRM" : " active");
        co_return CollectResult{std::to_string(batchId),
                                needConfirm ? "need_confirm" : "collected",
                                batchPublished};
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx collect db error: " << e.base().what();
        co_return CollectResult{"", "db_error", batchPublished};
    }
}

void startScheduler()
{
    // 中行约 5 分钟一批（预研）；启动 10s 后首采，此后每 300s。
    // CoinGecko/OKX 在运行环境（Kali）实测不可达 → 加密采集不调度，
    // 走管理员手动发布兜底（三级降级最后一级，预研预案）。
    // async_run 接收「可调用体」（内部 coro() 取帧），不是 Task 对象（实测编译错）
    auto* loop = drogon::app().getLoop();
    loop->runAfter(10.0, [] {
        drogon::async_run([]() -> drogon::Task<> {
            co_await collectBoc();
            co_return;
        });
    });
    loop->runEvery(300.0, [] {
        drogon::async_run([]() -> drogon::Task<> {
            co_await collectBoc();
            co_return;
        });
    });
}

// =====================================================================
// 管理端：牌价批次列表 / 手动发布 / 波动确认 / 采集触发 / 数据源管理
// =====================================================================
drogon::Task<HttpResponsePtr> adminRates(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status",
                                     {"draft", "active", "superseded"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM fx_rate_batch WHERE (status = ? OR ? = '')",
            status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT batch_id, source_type, status, need_confirm, quote_unit, "
            "       DATE_FORMAT(published_at, '%Y-%m-%d %H:%i:%s') AS published_at, "
            "       DATE_FORMAT(collected_at, '%Y-%m-%d %H:%i:%s') AS collected_at, "
            "       remark "
            "FROM fx_rate_batch WHERE (status = ? OR ? = '') "
            "ORDER BY batch_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            // batch_id 为内部键但管理端批次确认路径需要标识：用 batch_id 字符串
            //（fx_rate_batch 无 public_id，管理端内部标识，登记接口清单）
            item["batch_id"] = std::to_string(row["batch_id"].as<int64_t>());
            item["source_type"] = row["source_type"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["need_confirm"] = row["need_confirm"].as<int>() != 0;
            item["quote_unit"] = row["quote_unit"].as<int>();
            item["published_at"] = row["published_at"].as<std::string>();
            item["collected_at"] = row["collected_at"].as<std::string>();
            item["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin fx rates db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> publishManual(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    // items: [{currency_code, spot_buy, spot_sell, boc_conversion}]（源值=每100外币）
    Json::Value items;
    std::string remark;
    try {
        const auto& body = validate::jsonObject(req);
        remark = validate::optionalString(body, "remark", 255, "备注");
        if (!body["items"].isArray() || body["items"].empty())
            co_return failAuto(err::kBadRequest, "items 须为非空数组");
        items = body["items"];
        for (const auto& it : items) {
            const std::string code = it["currency_code"].asString();
            if (!isForexCcy(code))
                co_return failAuto(err::kBadRequest, "币种须为 USD/EUR/JPY/GBP/HKD");
            for (const char* k : {"spot_buy", "spot_sell", "boc_conversion"}) {
                if (!it[k].isString() || !decimal::isValid(it[k].asString(), 10, 8) ||
                    decimal::isZero(it[k].asString()))
                    co_return failAuto(err::kBadRequest,
                                       std::string(k) + " 须为大于 0 的数字（每 100 外币源值）");
            }
        }
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        // 手动批次 published_at=NOW(3)（生效时间）；UK 冲突概率极低，撞则 40901
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO fx_rate_batch(source_id, source_type, published_at, collected_at, "
            "quote_unit, status, need_confirm, operator_id, remark) "
            "VALUES(NULL, 'manual', NOW(3), NOW(3), 100, 'active', 0, ?, ?)",
            operatorId,
            remark.empty() ? std::optional<std::string>{} : std::optional<std::string>{remark});
        const int64_t batchId = static_cast<int64_t>(ins.insertId());
        for (const auto& it : items) {
            const std::string code = it["currency_code"].asString();
            const std::string sb = it["spot_buy"].asString();
            const std::string ss = it["spot_sell"].asString();
            const std::string cv = it["boc_conversion"].asString();
            std::string cnName;
            for (const auto& [cn, c] : cnNameToCode())
                if (c == code) cnName = cn;
            co_await tr->execSqlCoro(
                "INSERT INTO fx_rate_item(batch_id, currency_code, currency_cn_name, "
                "spot_buy, cash_buy, spot_sell, cash_sell, boc_conversion, "
                "norm_spot_buy, norm_spot_sell, norm_conversion) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, ?, "
                "CAST(? AS DECIMAL(18,8))/100, CAST(? AS DECIMAL(18,8))/100, "
                "CAST(? AS DECIMAL(18,8))/100)",
                batchId, code, cnName, sb, sb, ss, ss, cv, sb, ss, cv);
        }
        co_await tr->execSqlCoro(
            "UPDATE fx_rate_batch SET status = 'superseded' "
            "WHERE status = 'active' AND batch_id <> ?",
            batchId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "FX_MANUAL_PUBLISH";
        e.objectType = "FX_RATE_BATCH";
        e.objectId = std::to_string(batchId);
        e.afterValue = remark.empty() ? "手动发布备用牌价" : remark;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["batch_id"] = std::to_string(batchId);
        data["status"] = "active";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx manual publish db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> confirmBatch(const drogon::HttpRequestPtr& req,
                                           const std::string& batchId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    if (!allDigits(batchId))
        co_return failAuto(err::kBadRequest, "批次标识不合法");
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT batch_id, status, need_confirm FROM fx_rate_batch "
            "WHERE batch_id = ? FOR UPDATE",
            batchId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "批次不存在");
        }
        if (r[0]["need_confirm"].as<int>() == 0 ||
            r[0]["status"].as<std::string>() != "draft") {
            tr->rollback();
            co_return failAuto(err::kStatusInvalid, "该批次无需确认或已处理");
        }
        co_await tr->execSqlCoro(
            "UPDATE fx_rate_batch SET status = 'active', need_confirm = 0, "
            "confirmed_by = ?, confirmed_at = NOW(3) WHERE batch_id = ?",
            operatorId, batchId);
        co_await tr->execSqlCoro(
            "UPDATE fx_rate_batch SET status = 'superseded' "
            "WHERE status = 'active' AND batch_id <> ?",
            batchId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "FX_BATCH_CONFIRM";
        e.objectType = "FX_RATE_BATCH";
        e.objectId = batchId;
        e.afterValue = "异常波动确认激活";
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["batch_id"] = batchId;
        data["status"] = "active";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx confirm db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> collectNow(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    // HTTP 在事务外（collectBoc 内部自管短事务）
    const CollectResult cr = co_await collectBoc();
    // CP10：结果原因显式回传（duplicate=源端同批未更新 / fetch_failed=抓取失败 /
    // parse_empty / db_error / need_confirm=波动待确认），管理员可据此判断
    // 「无法抓到最新行情」是源端未发新批还是链路故障。
    std::string reasonText;
    if (cr.reason == "collected")           reasonText = "采集成功";
    else if (cr.reason == "need_confirm")   reasonText = "采集成功（波动超阈值，待确认）";
    else if (cr.reason == "duplicate")      reasonText = "源端同批已采集（中行未发布新批）";
    else if (cr.reason == "fetch_failed")   reasonText = "抓取失败（源不可达或非200）";
    else if (cr.reason == "parse_empty")    reasonText = "页面解析为空（源改版或无牌价）";
    else                                    reasonText = "落库失败";
    audit::Entry e;
    e.operatorId = operatorId;
    e.operatorRole = "ADMIN";
    e.actionType = "FX_COLLECT";
    e.objectType = "FX_RATE_BATCH";
    e.objectId = cr.batchId.empty() ? "-" : cr.batchId;
    e.afterValue = reasonText;
    e.requestId = requestId;
    e.ipAddress = auth::clientIp(req);
    e.result = (cr.reason == "fetch_failed" || cr.reason == "parse_empty" ||
                cr.reason == "db_error") ? "FAILED" : "SUCCESS";
    co_await audit::writeStandalone(e);
    Json::Value data;
    data["collected"] = !cr.batchId.empty();
    data["batch_id"] = cr.batchId;
    data["reason"] = cr.reason;
    data["reason_text"] = reasonText;
    data["source_published_at"] = cr.sourcePublished;
    co_return ok(data);
}

drogon::Task<HttpResponsePtr> adminSources(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT source_id, source_name, source_type, url, status, "
            "       DATE_FORMAT(updated_at, '%Y-%m-%d %H:%i:%s') AS updated_at "
            "FROM market_data_source ORDER BY source_id");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["source_id"] = std::to_string(row["source_id"].as<int64_t>());
            item["source_name"] = row["source_name"].as<std::string>();
            item["source_type"] = row["source_type"].as<std::string>();
            item["url"] = row["url"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["updated_at"] = row["updated_at"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx sources db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateSource(const drogon::HttpRequestPtr& req,
                                           const std::string& sourceId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    if (!allDigits(sourceId))
        co_return failAuto(err::kBadRequest, "数据源标识不合法");
    std::string status;
    try {
        const auto& body = validate::jsonObject(req);
        status = validate::requireEnum(body, "status", {"ACTIVE", "DISABLED"}, "状态");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT source_id, source_name, status FROM market_data_source "
            "WHERE source_id = ? FOR UPDATE",
            sourceId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "数据源不存在");
        }
        const std::string before = r[0]["status"].as<std::string>();
        co_await tr->execSqlCoro(
            "UPDATE market_data_source SET status = ? WHERE source_id = ?",
            status, sourceId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "DATA_SOURCE_UPDATE";
        e.objectType = "MARKET_DATA_SOURCE";
        e.objectId = sourceId;
        e.beforeValue = before;
        e.afterValue = status;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["source_id"] = sourceId;
        data["status"] = status;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx source update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::fx