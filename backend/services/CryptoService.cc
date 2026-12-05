#include "services/CryptoService.h"

#include "common/AddressRules.h"
#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Decimal.h"
#include "common/Numbers.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AccountService.h"
#include "services/AuditService.h"
#include "services/AuthService.h"
#include "services/ConfigService.h"

#include <regex>

namespace bank::cryptoasset {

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

// 数量形态：DECIMAL(36,18) 有效 8 位（DI-13）
bool isQuantity(const std::string& s)
{
    return decimal::isValid(s, 18, 8) && !decimal::isZero(s);
}

// CP11：地址校验迁至 common/AddressRules.h（按 crypto_network.address_format
// 字典键分发，CryptoService 与 ApprovalService 共用）。network→format 查字典。
drogon::Task<std::string> networkFormat(const std::shared_ptr<Transaction>& tr,
                                        int64_t assetId, const std::string& network)
{
    auto r = co_await tr->execSqlCoro(
        "SELECT address_format, status FROM crypto_network "
        "WHERE asset_id = ? AND network_code = ?",
        assetId, network);
    if (r.empty())
        throw db::BizFail{err::kBadRequest, "交易链不属于该资产或不存在"};
    if (r[0]["status"].as<std::string>() != "ACTIVE")
        throw db::BizFail{err::kStatusInvalid, "该交易链已停用"};
    co_return r[0]["address_format"].as<std::string>();
}

}  // namespace

// =====================================================================
// 行情（每资产最新价 v_latest_crypto_price；30min TTL 过期标识 BR-CR-01；
// USD→CNY 用中行折算价快照，可追溯 BR-CR-06）
// =====================================================================
drogon::Task<HttpResponsePtr> prices(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        const int ttl = co_await ConfigService::instance().getInt("crypto_price_ttl", 30);
        auto rows = co_await db->execSqlCoro(
            "SELECT a.asset_code, a.asset_name, a.display_decimals, "
            "       p.price, p.quote_currency, p.usd_cny_rate, p.cny_reference_price, "
            "       p.source, p.collected_at, "
            "       DATE_FORMAT(p.collected_at, '%Y-%m-%d %H:%i:%s') AS collected_fmt, "
            "       (p.collected_at >= DATE_SUB(NOW(3), INTERVAL ? MINUTE)) AS fresh, "
            // CP11 涨跌：较上一条价格快照（无前价 NULL；口径登记接口清单 §6.17）
            "       prev.price AS prev_price, "
            "       ROUND((p.price - prev.price) / prev.price * 100, 2) AS change_pct "
            "FROM crypto_asset a "
            "JOIN v_latest_crypto_price p ON p.asset_id = a.asset_id "
            "LEFT JOIN crypto_price prev ON prev.price_id = "
            "  (SELECT MAX(p2.price_id) FROM crypto_price p2 "
            "   WHERE p2.asset_id = a.asset_id AND p2.price_id < p.price_id) "
            "WHERE a.is_active = 1 ORDER BY a.sort_order",
            ttl);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["asset_name"] = row["asset_name"].as<std::string>();
            item["display_decimals"] = row["display_decimals"].as<int>();
            item["usd_price"] = row["price"].as<std::string>();
            item["quote_currency"] = row["quote_currency"].as<std::string>();
            item["usd_cny_rate"] = row["usd_cny_rate"].isNull() ? Json::Value()
                                     : Json::Value(row["usd_cny_rate"].as<std::string>());
            item["cny_reference_price"] = row["cny_reference_price"].isNull() ? Json::Value()
                                            : Json::Value(row["cny_reference_price"].as<std::string>());
            item["source"] = row["source"].as<std::string>();
            item["collected_at"] = row["collected_fmt"].as<std::string>();
            item["expired"] = row["fresh"].as<int>() == 0;
            item["prev_usd_price"] = row["prev_price"].isNull() ? Json::Value()
                                         : Json::Value(row["prev_price"].as<std::string>());
            item["change_pct"] = row["change_pct"].isNull() ? Json::Value()
                                     : Json::Value(row["change_pct"].as<std::string>());
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        data["ttl_minutes"] = ttl;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto prices db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 模拟买卖（BR-CR-02/03/04：同事务资金+订单+持仓；行情过期拒绝；
// 买入 quantity=CNY金额/CNY参考价 TRUNCATE 8 位；卖出金额=数量×参考价 ROUND 2；
// 移动加权成本；卖出已实现=金额−数量×均本；限额按 CNY 计 CRYPTO_BUY）
// =====================================================================
drogon::Task<HttpResponsePtr> order(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string assetCode, accountId, network, direction, amount, quantity, tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        assetCode = validate::requireString(body, "asset_code", 1, 16, "资产代码");
        accountId = validate::requireString(body, "account_id", 36, 36, "结算账户");
        // CP11：交易链必填（买卖都选链；字典校验在事务内 networkFormat）
        network = validate::requireString(body, "network", 1, 32, "交易链");
        direction = validate::requireEnum(body, "direction", {"BUY", "SELL"}, "交易方向");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        if (direction == "BUY") {
            amount = validate::requireString(body, "amount", 1, 20, "买入金额");
            if (!decimal::isPositiveAmount(amount))
                co_return failAuto(err::kAmountInvalid, "金额须为大于 0 的数字，最多两位小数");
        } else {
            quantity = validate::requireString(body, "quantity", 1, 30, "卖出数量");
            if (!isQuantity(quantity))
                co_return failAuto(err::kBadRequest, "数量须为大于 0 的数字，最多八位小数");
        }
        if (!allDigits(tradePwd))
            co_return failAuto(err::kBadRequest, "交易密码须为 6 位数字");
        if (idemKey.empty())
            co_return failAuto(err::kBadRequest, "缺少幂等键 Idempotency-Key");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    Json::Value canon;
    canon["asset_code"] = assetCode;
    canon["account_id"] = accountId;
    canon["network"] = network;
    canon["direction"] = direction;
    canon["amount"] = amount;
    canon["quantity"] = quantity;
    canon["trade_password"] = tradePwd;
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/crypto/orders", idemKey, digest,
                                     "crypto-order",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            auto ar = co_await tr->execSqlCoro(
                "SELECT asset_id, asset_name, is_active FROM crypto_asset WHERE asset_code = ?",
                assetCode);
            if (ar.empty())
                throw db::BizFail{err::kNotFound, "资产不存在"};
            if (ar[0]["is_active"].as<int>() == 0)
                throw db::BizFail{err::kStatusInvalid, "资产已停用，不可交易"};
            const int64_t assetId = ar[0]["asset_id"].as<int64_t>();

            // CP11：交易链字典校验（链属于该资产且 ACTIVE；40001/40902）
            co_await networkFormat(tr, assetId, network);

            // 最新价 + TTL 后端校验（BR-CR-01）
            const int ttl = co_await ConfigService::instance().getInt("crypto_price_ttl", 30);
            auto pr = co_await tr->execSqlCoro(
                "SELECT p.price_id, p.price, p.usd_cny_rate, p.cny_reference_price, "
                "       (p.collected_at >= DATE_SUB(NOW(3), INTERVAL ? MINUTE)) AS fresh "
                "FROM v_latest_crypto_price p WHERE p.asset_id = ?",
                ttl, assetId);
            if (pr.empty() || pr[0]["cny_reference_price"].isNull())
                throw db::BizFail{err::kQuoteExpired, "该资产暂无行情，请联系管理员发布"};
            if (pr[0]["fresh"].as<int>() == 0)
                throw db::BizFail{err::kQuoteExpired,
                                  "行情已超过有效期（" + std::to_string(ttl) + " 分钟），暂停交易"};
            const int64_t priceId = pr[0]["price_id"].as<int64_t>();
            const std::string cnyPrice = pr[0]["cny_reference_price"].as<std::string>();
            const std::string usdPrice = pr[0]["price"].as<std::string>();
            const std::string usdRate = pr[0]["usd_cny_rate"].isNull()
                                            ? "" : pr[0]["usd_cny_rate"].as<std::string>();

            // 结算账户：本人 CNY ACTIVE + 行锁 + 交易密码
            auto acc = co_await tr->execSqlCoro(
                "SELECT account_id, currency_code FROM bank_account "
                "WHERE public_id = ? AND user_id = ?",
                accountId, userId);
            if (acc.empty())
                throw db::BizFail{err::kForbidden, "结算账户不存在或不属于本人"};
            if (acc[0]["currency_code"].as<std::string>() != "CNY")
                throw db::BizFail{err::kBadRequest, "加密货币模拟交易仅支持人民币账户"};
            const int64_t accId = acc[0]["account_id"].as<int64_t>();
            const auto locks = co_await db::lockAccountsForUpdate(tr, {accId});
            if (locks.empty())
                throw db::BizFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
            const std::string accStatus = locks[0]["status"].as<std::string>();
            if (direction == "BUY" && accStatus != "ACTIVE")
                throw db::BizFail{err::kStatusInvalid, "账户非正常状态，禁止买入"};
            if (direction == "SELL" && accStatus == "CLOSED")
                throw db::BizFail{err::kStatusInvalid, "入账账户已销户"};
            co_await db::checkTradePwd(tr, userId, tradePwd);

            const std::string orderNo = co_await numbers::bizNo(tr, "CR", "seq_cr", 8);
            const std::string orderPublic = crypto::uuidV4();
            Json::Value data;
            data["public_id"] = orderPublic;
            data["order_no"] = orderNo;
            data["asset_code"] = assetCode;
            data["network"] = network;
            data["direction"] = direction;
            data["price_snapshot"] = cnyPrice;
            data["usd_price"] = usdPrice;
            data["usd_cny_rate"] = usdRate.empty() ? Json::Value() : Json::Value(usdRate);

            std::string qty, cnyAmount, realized;
            if (direction == "BUY") {
                // 限额（CRYPTO_BUY，CNY 口径）
                bool overPer = false, overDaily = false;
                const int lc = co_await db::checkLimit(tr, userId, "CRYPTO_BUY", amount,
                                                       overPer, overDaily);
                if (lc == err::kStatusInvalid)
                    throw db::BizFail{err::kStatusInvalid, "加密买入服务已暂停"};
                if (overPer)
                    throw db::BizFail{err::kLimitExceeded, "超过单笔加密买入限额"};
                if (overDaily)
                    throw db::BizFail{err::kLimitExceeded, "超过日累计加密买入限额"};
                auto bal = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,2)) <= balance - frozen_amount) AS ok "
                    "FROM bank_account WHERE account_id = ?",
                    amount, accId);
                if (bal[0]["ok"].as<int>() == 0)
                    throw db::BizFail{err::kBalanceInsufficient, "可用余额不足"};
                // quantity = TRUNCATE(金额/参考价, 8)（DI-13 有效 8 位）
                auto calc = co_await tr->execSqlCoro(
                    "SELECT TRUNCATE(CAST(? AS DECIMAL(18,2)) / CAST(? AS DECIMAL(24,8)), 8) AS q",
                    amount, cnyPrice);
                qty = calc[0]["q"].as<std::string>();
                if (decimal::isZero(qty))
                    throw db::BizFail{err::kAmountInvalid, "金额过小，不足以确认最小数量"};
                cnyAmount = amount;
            } else {
                // 持仓行锁 + 数量守卫（BR-CR-03 卖出不得超持仓）
                auto pos = co_await tr->execSqlCoro(
                    "SELECT position_id, quantity, avg_cost FROM crypto_position "
                    "WHERE user_id = ? AND asset_id = ? AND status = 'HOLDING' FOR UPDATE",
                    userId, assetId);
                if (pos.empty())
                    throw db::BizFail{err::kBalanceInsufficient, "无该资产持仓"};
                auto enough = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(36,18)) <= quantity) AS ok "
                    "FROM crypto_position WHERE position_id = ?",
                    quantity, pos[0]["position_id"].as<int64_t>());
                if (enough[0]["ok"].as<int>() == 0)
                    throw db::BizFail{err::kBalanceInsufficient, "卖出数量超过持仓"};
                qty = quantity;
                auto calc = co_await tr->execSqlCoro(
                    "SELECT ROUND(CAST(? AS DECIMAL(36,18)) * CAST(? AS DECIMAL(24,8)), 2) AS amt, "
                    "       ROUND(CAST(? AS DECIMAL(36,18)) * CAST(? AS DECIMAL(24,8)), 2) "
                    "         - ROUND(CAST(? AS DECIMAL(36,18)) * CAST(? AS DECIMAL(24,8)), 2) AS realized",
                    qty, cnyPrice, qty, cnyPrice, qty,
                    pos[0]["avg_cost"].as<std::string>());
                cnyAmount = calc[0]["amt"].as<std::string>();
                realized = calc[0]["realized"].as<std::string>();
                if (decimal::isZero(cnyAmount))
                    throw db::BizFail{err::kAmountInvalid, "卖出金额过小"};
            }

            const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
            const std::string txnPublic = crypto::uuidV4();
            co_await tr->execSqlCoro(
                "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, "
                "currency_code, status, biz_order_no, counterparty_snapshot, remark, txn_time) "
                "VALUES(?, ?, ?, ?, ?, 'CNY', 'SUCCESS', ?, ?, '加密货币模拟交易', NOW(3))",
                txnPublic, txnNo, userId,
                direction == "BUY" ? "CRYPTO_BUY" : "CRYPTO_SELL",
                cnyAmount, orderNo, assetCode);
            const auto tid = co_await tr->execSqlCoro(
                "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
                "FROM `transaction` WHERE public_id = ?",
                txnPublic);
            const int64_t txnId = tid[0]["txn_id"].as<int64_t>();

            co_await tr->execSqlCoro(
                "INSERT INTO crypto_order(public_id, order_no, user_id, asset_id, network, account_id, "
                "direction, quantity, price_snapshot, price_id, usd_price, usd_cny_rate, "
                "cny_amount, realized_income, txn_id, status) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'SUCCESS')",
                orderPublic, orderNo, userId, assetId, network, accId, direction,
                qty, cnyPrice, priceId, usdPrice,
                usdRate.empty() ? std::optional<std::string>{} : std::optional<std::string>{usdRate},
                cnyAmount,
                realized.empty() ? std::optional<std::string>{} : std::optional<std::string>{realized},
                txnId);

            if (direction == "BUY") {
                // 移动加权平均成本（CNY）：new_avg=(旧数量×旧均本+金额)/(旧数量+新数量)
                co_await tr->execSqlCoro(
                    "INSERT INTO crypto_position(user_id, asset_id, quantity, avg_cost, "
                    "realized_income, status) VALUES(?, ?, ?, ?, 0, 'HOLDING') "
                    "ON DUPLICATE KEY UPDATE "
                    "avg_cost = (quantity * avg_cost + CAST(? AS DECIMAL(18,2))) "
                    "           / (quantity + CAST(? AS DECIMAL(36,18))), "
                    "quantity = quantity + CAST(? AS DECIMAL(36,18)), status = 'HOLDING'",
                    userId, assetId, qty, cnyPrice, cnyAmount, qty, qty);
                if (!co_await db::debitAccount(tr, accId, cnyAmount))
                    throw db::BizFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
                const std::string bal = co_await db::balanceOf(tr, accId);
                co_await db::insertFlow(tr, accId, txnId, "DEBIT", cnyAmount, "CNY", bal);
                co_await db::accrueLimit(tr, userId, "CRYPTO_BUY", cnyAmount);
                data["balance_after"] = bal;
            } else {
                // 清仓阈值：数量 < 0.00000001（有效 8 位最小单位）视为 CLOSED
                co_await tr->execSqlCoro(
                    "UPDATE crypto_position SET "
                    "quantity = CASE WHEN quantity - CAST(? AS DECIMAL(36,18)) < 0.00000001 THEN 0 "
                    "        ELSE quantity - CAST(? AS DECIMAL(36,18)) END, "
                    "realized_income = realized_income + CAST(? AS DECIMAL(18,2)), "
                    "status = CASE WHEN quantity - CAST(? AS DECIMAL(36,18)) < 0.00000001 "
                    "         THEN 'CLOSED' ELSE 'HOLDING' END "
                    "WHERE user_id = ? AND asset_id = ?",
                    qty, qty, realized, qty, userId, assetId);
                if (!co_await db::creditAccount(tr, accId, cnyAmount))
                    throw db::BizFail{err::kInternalError, "入账失败"};
                const std::string bal = co_await db::balanceOf(tr, accId);
                co_await db::insertFlow(tr, accId, txnId, "CREDIT", cnyAmount, "CNY", bal);
                data["balance_after"] = bal;
                data["realized_income"] = realized;
            }

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = direction == "BUY" ? "CRYPTO_BUY" : "CRYPTO_SELL";
            e.objectType = "CRYPTO_ORDER";
            e.objectId = orderPublic;
            e.afterValue = assetCode + " " + direction + " " + qty + " @" + cnyPrice;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            data["quantity"] = qty;
            data["cny_amount"] = cnyAmount;
            data["status"] = "SUCCESS";
            data["txn_no"] = txnNo;
            data["txn_time"] = tid[0]["t"].as<std::string>();
            co_return data;
        });
}

// =====================================================================
// 持仓（市值=数量×最新参考价；浮动=(参考价−均本)×数量；已实现单列不重复计入）
// =====================================================================
drogon::Task<HttpResponsePtr> positions(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status", {"HOLDING", "CLOSED"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM crypto_position "
            "WHERE user_id = ? AND (status = ? OR ? = '')",
            userId, status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT p.position_id, a.asset_code, a.asset_name, p.quantity, p.avg_cost, "
            "       p.realized_income, p.status, lp.cny_reference_price, "
            "       ROUND(p.quantity * lp.cny_reference_price, 2) AS market_value, "
            "       ROUND((lp.cny_reference_price - p.avg_cost) * p.quantity, 2) AS floating_income "
            "FROM crypto_position p "
            "JOIN crypto_asset a ON a.asset_id = p.asset_id "
            "LEFT JOIN v_latest_crypto_price lp ON lp.asset_id = p.asset_id "
            "WHERE p.user_id = ? AND (p.status = ? OR ? = '') "
            "ORDER BY p.position_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["asset_name"] = row["asset_name"].as<std::string>();
            item["quantity"] = row["quantity"].as<std::string>();
            item["avg_cost"] = row["avg_cost"].as<std::string>();
            item["realized_income"] = row["realized_income"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["latest_price"] = row["cny_reference_price"].isNull() ? Json::Value()
                                     : Json::Value(row["cny_reference_price"].as<std::string>());
            item["market_value"] = row["market_value"].isNull() ? Json::Value()
                                     : Json::Value(row["market_value"].as<std::string>());
            item["floating_income"] = row["floating_income"].isNull() ? Json::Value()
                                        : Json::Value(row["floating_income"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto positions db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 订单（分页 + direction/asset 筛选）
// =====================================================================
drogon::Task<HttpResponsePtr> listOrders(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string direction;
    try {
        pg = Paging::fromRequest(req);
        direction = validate::queryEnum(req, "direction", {"BUY", "SELL"}, "方向筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM crypto_order "
            "WHERE user_id = ? AND (direction = ? OR ? = '')",
            userId, direction, direction);
        auto rows = co_await db->execSqlCoro(
            "SELECT o.public_id, o.order_no, a.asset_code, o.network, o.direction, o.quantity, "
            "       o.price_snapshot, o.usd_price, o.usd_cny_rate, o.cny_amount, "
            "       o.realized_income, o.status, "
            "       DATE_FORMAT(o.created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM crypto_order o JOIN crypto_asset a ON a.asset_id = o.asset_id "
            "WHERE o.user_id = ? AND (o.direction = ? OR ? = '') "
            "ORDER BY o.order_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, direction, direction);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["order_no"] = row["order_no"].as<std::string>();
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["network"] = row["network"].as<std::string>();
            item["direction"] = row["direction"].as<std::string>();
            item["quantity"] = row["quantity"].as<std::string>();
            item["price_snapshot"] = row["price_snapshot"].as<std::string>();
            item["usd_price"] = row["usd_price"].isNull() ? Json::Value()
                                  : Json::Value(row["usd_price"].as<std::string>());
            item["usd_cny_rate"] = row["usd_cny_rate"].isNull() ? Json::Value()
                                     : Json::Value(row["usd_cny_rate"].as<std::string>());
            item["cny_amount"] = row["cny_amount"].as<std::string>();
            item["realized_income"] = row["realized_income"].isNull() ? Json::Value()
                                        : Json::Value(row["realized_income"].as<std::string>());
            item["status"] = row["status"].as<std::string>();
            item["created_at"] = row["created_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto orders db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 演示钱包（仅公开地址；前端二维码内容=地址；外链新窗口+离开提示）
// =====================================================================
drogon::Task<HttpResponsePtr> wallets(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT w.address_id, a.asset_code, a.asset_name, w.network, w.address, "
            "       w.label, w.explorer_url_template "
            "FROM demo_wallet_address w JOIN crypto_asset a ON a.asset_id = w.asset_id "
            "WHERE w.status = 'ACTIVE' ORDER BY w.address_id");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["asset_name"] = row["asset_name"].as<std::string>();
            item["network"] = row["network"].as<std::string>();
            item["address"] = row["address"].as<std::string>();
            item["label"] = row["label"].isNull() ? "" : row["label"].as<std::string>();
            item["explorer_url_template"] = row["explorer_url_template"].isNull() ? ""
                                              : row["explorer_url_template"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        data["disclaimer"] = "演示用途，非充值入口；链上余额不并入模拟持仓。";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto wallets db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理端：资产启停 / 手动发布备用价 / 地址管理
// =====================================================================
drogon::Task<HttpResponsePtr> adminAssets(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT a.asset_code, a.asset_name, a.display_decimals, a.is_active, "
            "       lp.price, lp.cny_reference_price, "
            "       DATE_FORMAT(lp.collected_at, '%Y-%m-%d %H:%i:%s') AS collected_at "
            "FROM crypto_asset a "
            "LEFT JOIN v_latest_crypto_price lp ON lp.asset_id = a.asset_id "
            "ORDER BY a.sort_order");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["asset_name"] = row["asset_name"].as<std::string>();
            item["display_decimals"] = row["display_decimals"].as<int>();
            item["is_active"] = row["is_active"].as<int>() != 0;
            item["latest_usd"] = row["price"].isNull() ? Json::Value()
                                   : Json::Value(row["price"].as<std::string>());
            item["latest_cny"] = row["cny_reference_price"].isNull() ? Json::Value()
                                   : Json::Value(row["cny_reference_price"].as<std::string>());
            item["collected_at"] = row["collected_at"].isNull() ? Json::Value()
                                     : Json::Value(row["collected_at"].as<std::string>());
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin crypto assets db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateAsset(const drogon::HttpRequestPtr& req,
                                          const std::string& assetCode)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    bool active = true;
    try {
        const auto& body = validate::jsonObject(req);
        if (!body["is_active"].isBool())
            co_return failAuto(err::kBadRequest, "is_active 须为布尔值");
        active = body["is_active"].asBool();
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT asset_id, is_active FROM crypto_asset WHERE asset_code = ? FOR UPDATE",
            assetCode);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "资产不存在");
        }
        co_await tr->execSqlCoro(
            "UPDATE crypto_asset SET is_active = ? WHERE asset_code = ?",
            active ? 1 : 0, assetCode);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "CRYPTO_ASSET_UPDATE";
        e.objectType = "CRYPTO_ASSET";
        e.objectId = assetCode;
        e.beforeValue = r[0]["is_active"].as<int>() ? "1" : "0";
        e.afterValue = active ? "1" : "0";
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["asset_code"] = assetCode;
        data["is_active"] = active;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto asset update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> publishPrice(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string assetCode, usdPrice;
    try {
        const auto& body = validate::jsonObject(req);
        assetCode = validate::requireString(body, "asset_code", 1, 16, "资产代码");
        usdPrice = validate::requireString(body, "usd_price", 1, 24, "USD 价格");
        if (!decimal::isValid(usdPrice, 16, 8) || decimal::isZero(usdPrice))
            co_return failAuto(err::kBadRequest, "价格须为大于 0 的数字（最多 8 位小数）");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto a = co_await tr->execSqlCoro(
            "SELECT asset_id FROM crypto_asset WHERE asset_code = ?", assetCode);
        if (a.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "资产不存在");
        }
        // USD→CNY 口径：中行折算价（v_usd_reference_rate，D5/BR-CR-06 可追溯）
        auto rate = co_await tr->execSqlCoro(
            "SELECT usd_cny_rate, batch_id FROM v_usd_reference_rate LIMIT 1");
        if (rate.empty()) {
            tr->rollback();
            co_return failAuto(err::kQuoteExpired, "无有效中行折算价，无法换算 CNY 参考价");
        }
        const std::string usdRate = rate[0]["usd_cny_rate"].as<std::string>();
        const int64_t fxBatchId = rate[0]["batch_id"].as<int64_t>();
        auto calc = co_await tr->execSqlCoro(
            "SELECT CAST(? AS DECIMAL(24,8)) * CAST(? AS DECIMAL(18,8)) AS cny",
            usdPrice, usdRate);
        const std::string cnyRef = calc[0]["cny"].as<std::string>();
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO crypto_price(asset_id, source, symbol, quote_currency, price, "
            "usd_cny_rate, fx_batch_id, cny_reference_price, market_ts, collected_at) "
            "VALUES(?, 'manual', ?, 'USD', ?, ?, ?, ?, NULL, NOW(3))",
            a[0]["asset_id"].as<int64_t>(), assetCode, usdPrice, usdRate, fxBatchId, cnyRef);
        (void)ins;
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "CRYPTO_PRICE_PUBLISH";
        e.objectType = "CRYPTO_PRICE";
        e.objectId = assetCode;
        e.afterValue = usdPrice + " USD ×" + usdRate + " = " + cnyRef + " CNY";
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["asset_code"] = assetCode;
        data["usd_price"] = usdPrice;
        data["usd_cny_rate"] = usdRate;
        data["cny_reference_price"] = cnyRef;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto price publish db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> adminWallets(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT w.address_id, a.asset_code, w.network, w.address, w.label, "
            "       w.explorer_url_template, w.status "
            "FROM demo_wallet_address w JOIN crypto_asset a ON a.asset_id = w.asset_id "
            "ORDER BY w.address_id");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["address_id"] = std::to_string(row["address_id"].as<int64_t>());
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["network"] = row["network"].as<std::string>();
            item["address"] = row["address"].as<std::string>();
            item["label"] = row["label"].isNull() ? "" : row["label"].as<std::string>();
            item["explorer_url_template"] = row["explorer_url_template"].isNull() ? ""
                                              : row["explorer_url_template"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin wallets db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> createWallet(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string assetCode, network, address, label, explorer;
    try {
        const auto& body = validate::jsonObject(req);
        assetCode = validate::requireString(body, "asset_code", 1, 16, "资产代码");
        network = validate::requireString(body, "network", 1, 32, "网络");
        address = validate::requireString(body, "address", 8, 128, "地址");
        label = validate::optionalString(body, "label", 64, "标签");
        explorer = validate::optionalString(body, "explorer_url_template", 255, "浏览器链接模板");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto a = co_await tr->execSqlCoro(
            "SELECT asset_id FROM crypto_asset WHERE asset_code = ?", assetCode);
        if (a.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "资产不存在");
        }
        // CP11：链字典校验 + 按 address_format 分发地址校验（AddressRules.h）
        std::string fmt;
        try {
            fmt = co_await networkFormat(tr, a[0]["asset_id"].as<int64_t>(), network);
        } catch (const db::BizFail& bf) {
            tr->rollback();
            co_return failAuto(bf.code, bf.msg);
        }
        if (!address::addressValidForFormat(fmt, address)) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, "地址格式与网络不匹配（BR-CR-05）");
        }
        auto dup = co_await tr->execSqlCoro(
            "SELECT address_id FROM demo_wallet_address WHERE asset_id = ? AND network = ?",
            a[0]["asset_id"].as<int64_t>(), network);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "该资产此网络已有演示地址");
        }
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO demo_wallet_address(asset_id, network, address, label, "
            "explorer_url_template, status) VALUES(?, ?, ?, ?, ?, 'ACTIVE')",
            a[0]["asset_id"].as<int64_t>(), network, address,
            label.empty() ? std::optional<std::string>{} : std::optional<std::string>{label},
            explorer.empty() ? std::optional<std::string>{} : std::optional<std::string>{explorer});
        const int64_t addressId = static_cast<int64_t>(ins.insertId());
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "WALLET_CREATE";
        e.objectType = "DEMO_WALLET";
        e.objectId = std::to_string(addressId);
        e.afterValue = assetCode + "/" + network;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["address_id"] = std::to_string(addressId);
        data["status"] = "ACTIVE";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wallet create db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateWallet(const drogon::HttpRequestPtr& req,
                                           const std::string& addressId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    if (!allDigits(addressId))
        co_return failAuto(err::kBadRequest, "地址标识不合法");
    std::string label, status;
    try {
        const auto& body = validate::jsonObject(req);
        label = validate::optionalString(body, "label", 64, "标签");
        if (body.isMember("status") && !body["status"].isNull())
            status = validate::requireEnum(body, "status", {"ACTIVE", "DISABLED"}, "状态");
        if (label.empty() && status.empty())
            co_return failAuto(err::kBadRequest, "至少提供一项要修改的内容");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT address_id, status FROM demo_wallet_address WHERE address_id = ? FOR UPDATE",
            addressId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "地址不存在");
        }
        co_await tr->execSqlCoro(
            "UPDATE demo_wallet_address SET "
            "label = CASE WHEN ? = '' THEN label ELSE ? END, "
            "status = CASE WHEN ? = '' THEN status ELSE ? END "
            "WHERE address_id = ?",
            label, label, status, status, addressId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "WALLET_UPDATE";
        e.objectType = "DEMO_WALLET";
        e.objectId = addressId;
        e.beforeValue = r[0]["status"].as<std::string>();
        e.afterValue = status.empty() ? r[0]["status"].as<std::string>() : status;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["address_id"] = addressId;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wallet update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// CP11：交易链字典（用户侧只读 ACTIVE；订单选链/钱包按链匹配的数据源）
// =====================================================================
drogon::Task<HttpResponsePtr> networks(const drogon::HttpRequestPtr& req)
{
    // GET 查询参数口径（与其余列表接口一致）；可选资产过滤
    const std::string assetCode = req->getParameter("asset_code");
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT n.network_code, n.network_name, n.address_format, "
            "       n.explorer_url_template, a.asset_code, a.asset_name "
            "FROM crypto_network n JOIN crypto_asset a ON a.asset_id = n.asset_id "
            "WHERE n.status = 'ACTIVE' AND a.is_active = 1 "
            "  AND (a.asset_code = ? OR ? = '') "
            "ORDER BY a.sort_order, n.sort_order",
            assetCode, assetCode);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["asset_name"] = row["asset_name"].as<std::string>();
            item["network_code"] = row["network_code"].as<std::string>();
            item["network_name"] = row["network_name"].as<std::string>();
            item["address_format"] = row["address_format"].as<std::string>();
            item["explorer_url_template"] = row["explorer_url_template"].isNull()
                ? Json::Value() : Json::Value(row["explorer_url_template"].as<std::string>());
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto networks db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// CP11：K线查询（Windows 侧 OKX 采集写入 crypto_kline，后端只读；
// UTC 桶口径；行情可视化非交易依据——成交仍用 crypto_price 快照）
// =====================================================================
drogon::Task<HttpResponsePtr> klines(const drogon::HttpRequestPtr& req)
{
    const std::string asset = req->getParameter("asset");
    const std::string intervalStr = req->getParameter("interval");
    const std::string limitStr = req->getParameter("limit");
    int interval = 60, limit = 200;
    try {
        if (asset.empty() || asset.size() > 16)
            co_return failAuto(err::kBadRequest, "asset 必填（资产代码）");
        if (!intervalStr.empty()) {
            interval = std::stoi(intervalStr);
            if (interval != 1 && interval != 5 && interval != 60 && interval != 1440)
                co_return failAuto(err::kBadRequest, "interval 须为 1/5/60/1440");
        }
        if (!limitStr.empty()) {
            limit = std::stoi(limitStr);
            if (limit < 1 || limit > 500)
                co_return failAuto(err::kBadRequest, "limit 须为 1–500");
        }
    } catch (const std::exception&) {
        co_return failAuto(err::kBadRequest, "interval/limit 须为整数");
    }
    try {
        auto db = db::bankDb();
        auto a = co_await db->execSqlCoro(
            "SELECT asset_id FROM crypto_asset WHERE asset_code = ?", asset);
        if (a.empty())
            co_return failAuto(err::kNotFound, "资产不存在");
        const int64_t assetId = a[0]["asset_id"].as<int64_t>();
        auto rows = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(bucket_ts, '%Y-%m-%d %H:%i:%s') AS bucket_ts, "
            "       open, high, low, close, volume, quote_currency, source "
            "FROM crypto_kline WHERE asset_id = ? AND interval_minutes = ? "
            "ORDER BY bucket_ts DESC LIMIT " + std::to_string(limit),
            assetId, interval);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["bucket_ts"] = row["bucket_ts"].as<std::string>();
            item["open"] = row["open"].as<std::string>();
            item["high"] = row["high"].as<std::string>();
            item["low"] = row["low"].as<std::string>();
            item["close"] = row["close"].as<std::string>();
            item["volume"] = row["volume"].isNull() ? Json::Value()
                                 : Json::Value(row["volume"].as<std::string>());
            item["source"] = row["source"].as<std::string>();
            list.append(item);
        }
        // DESC 取最近 N 根 → 反转为升序（echarts 时间轴从左到右）
        Json::Value asc(Json::arrayValue);
        for (int i = static_cast<int>(list.size()) - 1; i >= 0; --i)
            asc.append(list[i]);
        Json::Value data;
        data["asset_code"] = asset;
        data["interval_minutes"] = interval;
        data["quote_currency"] = rows.empty() ? "USDT" : rows[0]["quote_currency"].as<std::string>();
        data["list"] = asc;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto klines db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// CP11：用户自有钱包（添加/修改均走 WALLET_CHANGE 审核；
// user_wallet_change 每次申请新行规避 approval_record uk_biz；
// STORED 生成列 UK 兜底在途唯一，并发双提交撞 40901）
// =====================================================================
drogon::Task<HttpResponsePtr> myWallets(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT w.public_id, w.network, w.address, w.label, w.status, "
            "       a.asset_code, a.asset_name, n.network_name, n.explorer_url_template, "
            "       DATE_FORMAT(w.updated_at, '%Y-%m-%d %H:%i:%s') AS updated_at, "
            "       c.public_id AS pending_public_id, c.change_type AS pending_type, "
            "       c.new_address AS pending_address, "
            "       DATE_FORMAT(c.applied_at, '%Y-%m-%d %H:%i:%s') AS pending_applied_at "
            "FROM user_wallet_address w "
            "JOIN crypto_asset a ON a.asset_id = w.asset_id "
            "JOIN crypto_network n ON n.asset_id = w.asset_id AND n.network_code = w.network "
            "LEFT JOIN user_wallet_change c ON c.wallet_id = w.wallet_id AND c.status = 'PENDING' "
            "WHERE w.user_id = ? ORDER BY a.sort_order, w.wallet_id",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["asset_name"] = row["asset_name"].as<std::string>();
            item["network"] = row["network"].as<std::string>();
            item["network_name"] = row["network_name"].as<std::string>();
            item["address"] = row["address"].as<std::string>();
            item["label"] = row["label"].isNull() ? Json::Value()
                                : Json::Value(row["label"].as<std::string>());
            item["status"] = row["status"].as<std::string>();
            item["explorer_url_template"] = row["explorer_url_template"].isNull()
                ? Json::Value() : Json::Value(row["explorer_url_template"].as<std::string>());
            item["updated_at"] = row["updated_at"].as<std::string>();
            if (row["pending_public_id"].isNull()) {
                item["pending"] = Json::Value();
            } else {
                Json::Value p;
                p["application_public_id"] = row["pending_public_id"].as<std::string>();
                p["change_type"] = row["pending_type"].as<std::string>();
                p["new_address"] = row["pending_address"].as<std::string>();
                p["applied_at"] = row["pending_applied_at"].as<std::string>();
                item["pending"] = p;
            }
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "my wallets db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// 钱包申请公共落库（ADD/MODIFY 共用；调用方已完成校验，事务内）
drogon::Task<Json::Value> insertWalletChange(
    const std::shared_ptr<Transaction>& tr, int64_t userId,
    const std::string& changeType, int64_t assetId, const std::string& assetCode,
    const std::string& network, const std::string& newAddress,
    const std::string& oldAddress, const std::string& label,
    const std::optional<int64_t>& walletId)
{
    const std::string no = co_await numbers::bizNo(tr, "WA", "seq_app", 8);
    const std::string pub = crypto::uuidV4();
    co_await tr->execSqlCoro(
        "INSERT INTO user_wallet_change "
        "(public_id, application_no, user_id, wallet_id, change_type, asset_id, network, "
        " old_address, new_address, label, status, applied_at) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'PENDING', NOW(3))",
        pub, no, userId, walletId, changeType, assetId, network,
        oldAddress.empty() ? std::optional<std::string>{} : std::optional<std::string>{oldAddress},
        newAddress,
        label.empty() ? std::optional<std::string>{} : std::optional<std::string>{label});
    const int64_t changeId = static_cast<int64_t>(
        (co_await tr->execSqlCoro(
            "SELECT change_id FROM user_wallet_change WHERE public_id = ?", pub))[0]["change_id"]
            .as<int64_t>());
    // apply_detail ≤512：仅摘要键（全量在申请行；label 不进 detail）
    Json::Value detail;
    detail["change_type"] = changeType;
    detail["asset_code"] = assetCode;
    detail["network"] = network;
    detail["old_address"] = oldAddress;
    detail["new_address"] = newAddress;
    Json::FastWriter w;
    co_await account::insertApproval(tr, "WALLET_CHANGE", changeId, w.write(detail), userId);
    Json::Value data;
    data["application_public_id"] = pub;
    data["application_no"] = no;
    data["status"] = "PENDING";
    co_return data;
}

drogon::Task<HttpResponsePtr> addMyWallet(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string assetCode, network, address, label;
    try {
        const auto& body = validate::jsonObject(req);
        assetCode = validate::requireString(body, "asset_code", 1, 16, "资产代码");
        network = validate::requireString(body, "network", 1, 32, "交易链");
        address = validate::requireString(body, "address", 8, 128, "钱包地址");
        label = validate::optionalString(body, "label", 64, "标签");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto a = co_await tr->execSqlCoro(
            "SELECT asset_id FROM crypto_asset WHERE asset_code = ? AND is_active = 1", assetCode);
        if (a.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "资产不存在或已停用");
        }
        const int64_t assetId = a[0]["asset_id"].as<int64_t>();
        std::string fmt;
        try {
            fmt = co_await networkFormat(tr, assetId, network);
        } catch (const db::BizFail& bf) {
            tr->rollback();
            co_return failAuto(bf.code, bf.msg);
        }
        if (!address::addressValidForFormat(fmt, address)) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, "地址格式与交易链不匹配（BR-CR-05）");
        }
        // 已有同链钱包（含在途添加）→ 40901
        auto dup = co_await tr->execSqlCoro(
            "SELECT wallet_id FROM user_wallet_address "
            "WHERE user_id = ? AND asset_id = ? AND network = ?",
            userId, assetId, network);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "该资产此链已有钱包，请走修改地址");
        }
        auto pend = co_await tr->execSqlCoro(
            "SELECT change_id FROM user_wallet_change "
            "WHERE user_id = ? AND asset_id = ? AND network = ? "
            "  AND change_type = 'ADD' AND status = 'PENDING'",
            userId, assetId, network);
        if (!pend.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "该资产此链已有在途添加申请");
        }
        Json::Value data = co_await insertWalletChange(
            tr, userId, "ADD", assetId, assetCode, network, address, "", label, std::nullopt);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "WALLET_ADD_APPLY";
        e.objectType = "USER_WALLET_CHANGE";
        e.objectId = data["application_public_id"].as<std::string>();
        e.afterValue = assetCode + "/" + network;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        // 生成列 UK 兜底：并发双提交撞唯一键 → 40901（1062）
        if (std::string(e.base().what()).find("1062") != std::string::npos)
            co_return failAuto(err::kConflict, "已有在途申请，请勿重复提交");
        LOG_ERROR << "wallet add db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> changeMyWallet(const drogon::HttpRequestPtr& req,
                                             const std::string& walletPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string newAddress, label;
    try {
        const auto& body = validate::jsonObject(req);
        newAddress = validate::requireString(body, "new_address", 8, 128, "新钱包地址");
        label = validate::optionalString(body, "label", 64, "标签");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto w = co_await tr->execSqlCoro(
            "SELECT w.wallet_id, w.asset_id, w.network, w.address, w.label, w.status, "
            "       a.asset_code "
            "FROM user_wallet_address w JOIN crypto_asset a ON a.asset_id = w.asset_id "
            "WHERE w.public_id = ? AND w.user_id = ?",
            walletPublicId, userId);
        if (w.empty())
            co_return failAuto(err::kForbidden, "钱包不存在或不属于本人");
        // Result 跨 co_await 先拷贝（Drogon 实测坑）
        const int64_t walletId = w[0]["wallet_id"].as<int64_t>();
        const int64_t assetId = w[0]["asset_id"].as<int64_t>();
        const std::string network = w[0]["network"].as<std::string>();
        const std::string oldAddress = w[0]["address"].as<std::string>();
        const std::string assetCode = w[0]["asset_code"].as<std::string>();
        const std::string oldLabel = w[0]["label"].isNull() ? "" : w[0]["label"].as<std::string>();
        const std::string wStatus = w[0]["status"].as<std::string>();
        if (wStatus != "ACTIVE") {
            tr->rollback();
            co_return failAuto(err::kStatusInvalid, "钱包已停用，不可修改");
        }
        if (newAddress == oldAddress && (label.empty() || label == oldLabel)) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, "新地址与标签均未变化，无需申请");
        }
        std::string fmt;
        try {
            fmt = co_await networkFormat(tr, assetId, network);
        } catch (const db::BizFail& bf) {
            tr->rollback();
            co_return failAuto(bf.code, bf.msg);
        }
        if (!address::addressValidForFormat(fmt, newAddress)) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, "地址格式与交易链不匹配（BR-CR-05）");
        }
        auto pend = co_await tr->execSqlCoro(
            "SELECT change_id FROM user_wallet_change "
            "WHERE wallet_id = ? AND status = 'PENDING'",
            walletId);
        if (!pend.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "该钱包已有在途修改申请");
        }
        Json::Value data = co_await insertWalletChange(
            tr, userId, "MODIFY", assetId, assetCode, network, newAddress, oldAddress,
            label.empty() ? oldLabel : label, walletId);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "WALLET_CHANGE_APPLY";
        e.objectType = "USER_WALLET_CHANGE";
        e.objectId = data["application_public_id"].as<std::string>();
        e.beforeValue = oldAddress;
        e.afterValue = newAddress;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        if (std::string(e.base().what()).find("1062") != std::string::npos)
            co_return failAuto(err::kConflict, "已有在途申请，请勿重复提交");
        LOG_ERROR << "wallet change db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> myWalletApplications(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status",
                                     {"PENDING", "APPROVED", "REJECTED"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM user_wallet_change "
            "WHERE user_id = ? AND (status = ? OR ? = '')",
            userId, status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT c.public_id, c.application_no, c.change_type, a.asset_code, c.network, "
            "       c.old_address, c.new_address, c.status, c.reject_reason, "
            "       DATE_FORMAT(c.applied_at, '%Y-%m-%d %H:%i:%s') AS applied_at, "
            "       DATE_FORMAT(c.reviewed_at, '%Y-%m-%d %H:%i:%s') AS reviewed_at "
            "FROM user_wallet_change c JOIN crypto_asset a ON a.asset_id = c.asset_id "
            "WHERE c.user_id = ? AND (c.status = ? OR ? = '') "
            "ORDER BY c.change_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["application_no"] = row["application_no"].as<std::string>();
            item["change_type"] = row["change_type"].as<std::string>();
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["network"] = row["network"].as<std::string>();
            item["old_address"] = row["old_address"].isNull() ? Json::Value()
                                      : Json::Value(row["old_address"].as<std::string>());
            item["new_address"] = row["new_address"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["reject_reason"] = row["reject_reason"].isNull() ? Json::Value()
                                        : Json::Value(row["reject_reason"].as<std::string>());
            item["applied_at"] = row["applied_at"].as<std::string>();
            item["reviewed_at"] = row["reviewed_at"].isNull() ? Json::Value()
                                      : Json::Value(row["reviewed_at"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wallet applications db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// CP11 管理端：链字典维护（小口径：增/改/启停，不删除——订单 FK 依赖字典行）
// =====================================================================
drogon::Task<HttpResponsePtr> adminNetworks(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT n.network_id, a.asset_code, a.asset_name, n.network_code, n.network_name, "
            "       n.address_format, n.explorer_url_template, n.sort_order, n.status "
            "FROM crypto_network n JOIN crypto_asset a ON a.asset_id = n.asset_id "
            "ORDER BY a.sort_order, n.sort_order");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["network_id"] = std::to_string(row["network_id"].as<int64_t>());
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["asset_name"] = row["asset_name"].as<std::string>();
            item["network_code"] = row["network_code"].as<std::string>();
            item["network_name"] = row["network_name"].as<std::string>();
            item["address_format"] = row["address_format"].as<std::string>();
            item["explorer_url_template"] = row["explorer_url_template"].isNull()
                ? Json::Value() : Json::Value(row["explorer_url_template"].as<std::string>());
            item["sort_order"] = row["sort_order"].as<int>();
            item["status"] = row["status"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin networks db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> createNetwork(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string assetCode, code, name, format, explorer;
    try {
        const auto& body = validate::jsonObject(req);
        assetCode = validate::requireString(body, "asset_code", 1, 16, "资产代码");
        code = validate::requireString(body, "network_code", 1, 32, "链代码");
        name = validate::requireString(body, "network_name", 1, 64, "链名称");
        format = validate::requireEnum(body, "address_format",
                                       {"BTC_BASE58_BECH32", "EVM_HEX"}, "地址格式");
        explorer = validate::optionalString(body, "explorer_url_template", 255, "浏览器链接模板");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto a = co_await tr->execSqlCoro(
            "SELECT asset_id FROM crypto_asset WHERE asset_code = ?", assetCode);
        if (a.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "资产不存在");
        }
        auto dup = co_await tr->execSqlCoro(
            "SELECT network_id FROM crypto_network WHERE asset_id = ? AND network_code = ?",
            a[0]["asset_id"].as<int64_t>(), code);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "该资产此链已存在");
        }
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO crypto_network(asset_id, network_code, network_name, address_format, "
            "explorer_url_template, sort_order) VALUES(?, ?, ?, ?, ?, 99)",
            a[0]["asset_id"].as<int64_t>(), code, name, format,
            explorer.empty() ? std::optional<std::string>{} : std::optional<std::string>{explorer});
        const int64_t networkId = static_cast<int64_t>(ins.insertId());
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "NETWORK_CREATE";
        e.objectType = "CRYPTO_NETWORK";
        e.objectId = std::to_string(networkId);
        e.afterValue = assetCode + "/" + code;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["network_id"] = std::to_string(networkId);
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "network create db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateNetwork(const drogon::HttpRequestPtr& req,
                                            const std::string& networkId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, explorer, status;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::optionalString(body, "network_name", 64, "链名称");
        explorer = validate::optionalString(body, "explorer_url_template", 255, "浏览器链接模板");
        if (body.isMember("status") && !body["status"].isNull()) {
            status = body["status"].asString();
            if (status != "ACTIVE" && status != "DISABLED")
                co_return failAuto(err::kBadRequest, "状态取值不合法");
        }
        if (name.empty() && explorer.empty() && status.empty())
            co_return failAuto(err::kBadRequest, "无可更新字段");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT network_id, network_name, status FROM crypto_network "
            "WHERE network_id = ? FOR UPDATE",
            networkId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "链不存在");
        }
        if (!name.empty())
            co_await tr->execSqlCoro(
                "UPDATE crypto_network SET network_name = ? WHERE network_id = ?", name, networkId);
        if (!explorer.empty())
            co_await tr->execSqlCoro(
                "UPDATE crypto_network SET explorer_url_template = ? WHERE network_id = ?",
                explorer, networkId);
        if (!status.empty())
            co_await tr->execSqlCoro(
                "UPDATE crypto_network SET status = ? WHERE network_id = ?", status, networkId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "NETWORK_UPDATE";
        e.objectType = "CRYPTO_NETWORK";
        e.objectId = networkId;
        e.beforeValue = r[0]["status"].as<std::string>();
        e.afterValue = status.empty() ? r[0]["status"].as<std::string>() : status;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["network_id"] = networkId;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "network update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::cryptoasset