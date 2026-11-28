#include "services/CryptoService.h"

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Decimal.h"
#include "common/Numbers.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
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

// 演示地址按网络校验（BR-CR-05）：Bitcoin Base58 1/3 开头 26–35 位或 bc1 bech32；
// Ethereum 0x + 40 hex（EIP-55 校验和不做大小写强校验，演示口径登记）
bool addressValidForNetwork(const std::string& network, const std::string& addr)
{
    if (network == "Bitcoin") {
        static const std::regex re("^(1[1-9A-HJ-NP-Za-km-z]{25,34}|3[1-9A-HJ-NP-Za-km-z]{25,34}|bc1[02-9ac-hj-np-z]{11,71})$");
        return std::regex_match(addr, re);
    }
    if (network == "Ethereum") {
        static const std::regex re("^0x[0-9a-fA-F]{40}$");
        return std::regex_match(addr, re);
    }
    return false;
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
            "       (p.collected_at >= DATE_SUB(NOW(3), INTERVAL ? MINUTE)) AS fresh "
            "FROM crypto_asset a "
            "JOIN v_latest_crypto_price p ON p.asset_id = a.asset_id "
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

    std::string assetCode, accountId, direction, amount, quantity, tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        assetCode = validate::requireString(body, "asset_code", 1, 16, "资产代码");
        accountId = validate::requireString(body, "account_id", 36, 36, "结算账户");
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
                "INSERT INTO crypto_order(public_id, order_no, user_id, asset_id, account_id, "
                "direction, quantity, price_snapshot, price_id, usd_price, usd_cny_rate, "
                "cny_amount, realized_income, txn_id, status) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'SUCCESS')",
                orderPublic, orderNo, userId, assetId, accId, direction,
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
            "SELECT o.public_id, o.order_no, a.asset_code, o.direction, o.quantity, "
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
        network = validate::requireEnum(body, "network", {"Bitcoin", "Ethereum"}, "网络");
        address = validate::requireString(body, "address", 8, 128, "地址");
        label = validate::optionalString(body, "label", 64, "标签");
        explorer = validate::optionalString(body, "explorer_url_template", 255, "浏览器链接模板");
        if (!addressValidForNetwork(network, address))
            co_return failAuto(err::kBadRequest, "地址格式与网络不匹配（BR-CR-05）");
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

}  // namespace bank::cryptoasset