#include "services/InvestmentService.h"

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

namespace bank::invest {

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

// 基金/理财通用：本人 CNY ACTIVE 账户解析 + 行锁 + 交易密码 + 余额检查
struct PayerCtx {
    int64_t accountId = 0;
};

drogon::Task<PayerCtx> lockPayer(
    const std::shared_ptr<Transaction>& tr,
    int64_t userId, const std::string& accountPublicId,
    const std::string& amount, const std::string& tradePwd)
{
    auto ar = co_await tr->execSqlCoro(
        "SELECT account_id, currency_code FROM bank_account "
        "WHERE public_id = ? AND user_id = ?",
        accountPublicId, userId);
    if (ar.empty())
        throw db::BizFail{err::kForbidden, "扣款账户不存在或不属于本人"};
    if (ar[0]["currency_code"].as<std::string>() != "CNY")
        throw db::BizFail{err::kBadRequest, "该业务仅支持人民币账户"};
    PayerCtx ctx;
    ctx.accountId = ar[0]["account_id"].as<int64_t>();
    const auto locks = co_await db::lockAccountsForUpdate(tr, {ctx.accountId});
    if (locks.empty())
        throw db::BizFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
    if (locks[0]["status"].as<std::string>() != "ACTIVE")
        throw db::BizFail{err::kStatusInvalid, "账户非正常状态（冻结/挂失/销户），禁止购买"};
    co_await db::checkTradePwd(tr, userId, tradePwd);
    auto bal = co_await tr->execSqlCoro(
        "SELECT (CAST(? AS DECIMAL(18,2)) <= balance - frozen_amount) AS ok "
        "FROM bank_account WHERE account_id = ?",
        amount, ctx.accountId);
    if (bal[0]["ok"].as<int>() == 0)
        throw db::BizFail{err::kBalanceInsufficient, "可用余额不足"};
    co_return ctx;
}

// 入账账户状态检查（赎回/兑付回款；LOST/FROZEN 允许转入，CLOSED 拒绝）
drogon::Task<> assertPayeeUsable(
    const std::shared_ptr<Transaction>& tr, int64_t accountId)
{
    const auto locks = co_await db::lockAccountsForUpdate(tr, {accountId});
    if (locks.empty())
        throw db::BizFail{err::kStatusInvalid, "入账账户状态已变化，请刷新后重试"};
    if (locks[0]["status"].as<std::string>() == "CLOSED")
        throw db::BizFail{err::kStatusInvalid, "入账账户已销户，无法回款"};
    co_return;
}

drogon::Task<int64_t> insertTxn(
    const std::shared_ptr<Transaction>& tr,
    int64_t userId, const std::string& txnType, const std::string& amount,
    const std::string& bizOrderNo, const std::string& counterparty,
    const std::string& remark, std::string& txnNoOut, std::string& txnTimeOut)
{
    txnNoOut = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
    const std::string txnPublic = crypto::uuidV4();
    co_await tr->execSqlCoro(
        "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, currency_code, "
        "status, biz_order_no, counterparty_snapshot, remark, txn_time) "
        "VALUES(?, ?, ?, ?, ?, 'CNY', 'SUCCESS', ?, ?, ?, NOW(3))",
        txnPublic, txnNoOut, userId, txnType, amount, bizOrderNo, counterparty, remark);
    const auto tid = co_await tr->execSqlCoro(
        "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
        "FROM `transaction` WHERE public_id = ?",
        txnPublic);
    txnTimeOut = tid[0]["t"].as<std::string>();
    co_return tid[0]["txn_id"].as<int64_t>();
}

}  // namespace

// =====================================================================
// 理财产品列表（ON_SALE；R3 风险提示由前端确认）
// =====================================================================
drogon::Task<HttpResponsePtr> listWealthProducts(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, product_name, risk_level, term_days, annual_yield, "
            "       min_amount, early_redeem_enabled "
            "FROM wealth_product WHERE status = 'ON_SALE' ORDER BY term_days");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["risk_level"] = row["risk_level"].as<std::string>();
            item["term_days"] = row["term_days"].as<int>();
            item["annual_yield"] = row["annual_yield"].as<std::string>();
            item["min_amount"] = row["min_amount"].as<std::string>();
            item["early_redeem_enabled"] = row["early_redeem_enabled"].as<int>() != 0;
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wealth product list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 购买理财（幂等；起购/上架/风险确认；年化快照 BR-WM-05；一单一持仓）
// =====================================================================
drogon::Task<HttpResponsePtr> buyWealth(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string productId, accountId, amount, tradePwd;
    bool riskConfirmed = false;
    try {
        const auto& body = validate::jsonObject(req);
        productId = validate::requireString(body, "product_id", 36, 36, "理财产品");
        accountId = validate::requireString(body, "account_id", 36, 36, "扣款账户");
        amount = validate::requireString(body, "amount", 1, 20, "购买金额");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        if (body.isMember("risk_confirmed") && body["risk_confirmed"].isBool())
            riskConfirmed = body["risk_confirmed"].asBool();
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
    canon["product_id"] = productId;
    canon["account_id"] = accountId;
    canon["amount"] = amount;
    canon["trade_password"] = tradePwd;
    canon["risk_confirmed"] = riskConfirmed;
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/wealth-orders", idemKey, digest, "wealth-buy",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            auto pr = co_await tr->execSqlCoro(
                "SELECT product_id, product_name, risk_level, term_days, annual_yield, "
                "       min_amount, status "
                "FROM wealth_product WHERE public_id = ?",
                productId);
            if (pr.empty())
                throw db::BizFail{err::kNotFound, "理财产品不存在"};
            if (pr[0]["status"].as<std::string>() != "ON_SALE")
                throw db::BizFail{err::kStatusInvalid, "产品已下架，不可购买"};
            if (pr[0]["risk_level"].as<std::string>() == "R3" && !riskConfirmed)
                throw db::BizFail{err::kBadRequest,
                                  "R3 进取型产品须先确认风险提示（risk_confirmed=true）"};
            auto minOk = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) >= CAST(? AS DECIMAL(18,2))) AS ok",
                amount, pr[0]["min_amount"].as<std::string>());
            if (minOk[0]["ok"].as<int>() == 0)
                throw db::BizFail{err::kAmountInvalid,
                                  "低于起购金额 " + pr[0]["min_amount"].as<std::string>() + " 元"};

            const auto payer = co_await lockPayer(tr, userId, accountId, amount, tradePwd);
            const int64_t prodId = pr[0]["product_id"].as<int64_t>();
            const int termDays = pr[0]["term_days"].as<int>();
            const std::string yield = pr[0]["annual_yield"].as<std::string>();

            auto dates = co_await tr->execSqlCoro(
                "SELECT DATE_FORMAT(CURDATE(), '%Y-%m-%d') AS s, "
                "       DATE_FORMAT(DATE_ADD(CURDATE(), INTERVAL ? DAY), '%Y-%m-%d') AS m",
                termDays);

            const std::string orderNo = co_await numbers::bizNo(tr, "WM", "seq_wm", 8);
            const std::string orderPublic = crypto::uuidV4();
            std::string txnNo, txnTime;
            const int64_t txnId = co_await insertTxn(
                tr, userId, "WM_BUY", amount, orderNo,
                pr[0]["product_name"].as<std::string>(), "理财产品购买", txnNo, txnTime);

            co_await tr->execSqlCoro(
                "INSERT INTO wealth_order(public_id, order_no, user_id, product_id, account_id, "
                "amount, annual_yield_snapshot, term_days_snapshot, start_date, maturity_date, "
                "status, txn_id) VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, 'CONFIRMED', ?)",
                orderPublic, orderNo, userId, prodId, payer.accountId,
                amount, yield, termDays,
                dates[0]["s"].as<std::string>(), dates[0]["m"].as<std::string>(), txnId);
            auto oid = co_await tr->execSqlCoro(
                "SELECT order_id FROM wealth_order WHERE public_id = ?", orderPublic);
            co_await tr->execSqlCoro(
                "INSERT INTO wealth_position(user_id, product_id, order_id, principal, "
                "start_date, maturity_date, status) VALUES(?, ?, ?, ?, ?, ?, 'HOLDING')",
                userId, prodId, oid[0]["order_id"].as<int64_t>(), amount,
                dates[0]["s"].as<std::string>(), dates[0]["m"].as<std::string>());

            if (!co_await db::debitAccount(tr, payer.accountId, amount))
                throw db::BizFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
            const std::string balAfter = co_await db::balanceOf(tr, payer.accountId);
            co_await db::insertFlow(tr, payer.accountId, txnId, "DEBIT", amount, "CNY", balAfter);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "WM_BUY";
            e.objectType = "WEALTH_ORDER";
            e.objectId = orderPublic;
            e.afterValue = amount + " CNY " + pr[0]["product_name"].as<std::string>();
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            Json::Value data;
            data["public_id"] = orderPublic;
            data["order_no"] = orderNo;
            data["txn_no"] = txnNo;
            data["product_name"] = pr[0]["product_name"].as<std::string>();
            data["amount"] = amount;
            data["annual_yield"] = yield;
            data["term_days"] = termDays;
            data["start_date"] = dates[0]["s"].as<std::string>();
            data["maturity_date"] = dates[0]["m"].as<std::string>();
            data["status"] = "CONFIRMED";
            data["balance_after"] = balAfter;
            data["txn_time"] = txnTime;
            co_return data;
        });
}

// =====================================================================
// 理财持仓（分页；浮动收益 = 本金×年化×已持天数/365，SQL 计算）
// =====================================================================
drogon::Task<HttpResponsePtr> wealthPositions(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status", {"HOLDING", "SETTLED"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM wealth_position "
            "WHERE user_id = ? AND (status = ? OR ? = '')",
            userId, status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT w.position_id, o.public_id AS order_public_id, o.order_no, "
            "       p.product_name, p.risk_level, w.principal, o.annual_yield_snapshot, "
            "       DATE_FORMAT(w.start_date, '%Y-%m-%d') AS start_date, "
            "       DATE_FORMAT(w.maturity_date, '%Y-%m-%d') AS maturity_date, w.status, "
            "       o.actual_income, "
            "       ROUND(w.principal * o.annual_yield_snapshot "
            "             * GREATEST(0, DATEDIFF(LEAST(CURDATE(), w.maturity_date), w.start_date)) "
            "             / 365, 2) AS floating_income "
            "FROM wealth_position w "
            "JOIN wealth_order o ON o.order_id = w.order_id "
            "JOIN wealth_product p ON p.product_id = w.product_id "
            "WHERE w.user_id = ? AND (w.status = ? OR ? = '') "
            "ORDER BY w.position_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["order_public_id"] = row["order_public_id"].as<std::string>();
            item["order_no"] = row["order_no"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["risk_level"] = row["risk_level"].as<std::string>();
            item["principal"] = row["principal"].as<std::string>();
            item["annual_yield"] = row["annual_yield_snapshot"].as<std::string>();
            item["start_date"] = row["start_date"].as<std::string>();
            item["maturity_date"] = row["maturity_date"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["floating_income"] = row["floating_income"].as<std::string>();
            item["actual_income"] = row["actual_income"].isNull()
                                        ? Json::Value() : Json::Value(row["actual_income"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wealth positions db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 到期赎回（手工路径；批量路径见 sp_settle_wealth_maturity。
// 幂等：状态守卫 + wealth_income PAID 唯一；本息入账 单利算头不算尾）
// =====================================================================
drogon::Task<HttpResponsePtr> redeemWealth(const drogon::HttpRequestPtr& req,
                                           const std::string& orderPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");
    std::string tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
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
    canon["order_id"] = orderPublicId;
    canon["trade_password"] = tradePwd;
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/wealth-orders/redeem", idemKey, digest,
                                     "wealth-redeem",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            auto orow = co_await tr->execSqlCoro(
                "SELECT order_id, order_no, user_id, product_id, account_id, amount, "
                "       annual_yield_snapshot, start_date, maturity_date, status "
                "FROM wealth_order WHERE public_id = ? FOR UPDATE",
                orderPublicId);
            if (orow.empty() || orow[0]["user_id"].as<int64_t>() != userId)
                throw db::BizFail{err::kForbidden, "理财订单不存在或不属于本人"};
            const auto o = orow[0];
            if (o["status"].as<std::string>() != "CONFIRMED")
                throw db::BizFail{err::kStatusInvalid, "订单已兑付或已赎回，不可重复操作"};
            auto due = co_await tr->execSqlCoro(
                "SELECT (maturity_date <= CURDATE()) AS ok FROM wealth_order WHERE order_id = ?",
                o["order_id"].as<int64_t>());
            if (due[0]["ok"].as<int>() == 0)
                throw db::BizFail{err::kStatusInvalid,
                                  "尚未到期（到期日 " + o["maturity_date"].as<std::string>() +
                                      "），本产品不支持提前赎回"};
            co_await db::checkTradePwd(tr, userId, tradePwd);

            const int64_t orderId = o["order_id"].as<int64_t>();
            const int64_t accountId = o["account_id"].as<int64_t>();
            co_await assertPayeeUsable(tr, accountId);

            const std::string principal = o["amount"].as<std::string>();
            auto calc = co_await tr->execSqlCoro(
                "SELECT DATEDIFF(CURDATE(), ?) AS days, "
                "       ROUND(CAST(? AS DECIMAL(18,2)) * CAST(? AS DECIMAL(9,6)) "
                "             * DATEDIFF(CURDATE(), ?) / 365, 2) AS income",
                o["start_date"].as<std::string>(), principal,
                o["annual_yield_snapshot"].as<std::string>(),
                o["start_date"].as<std::string>());
            const int days = calc[0]["days"].as<int>();
            const std::string income = calc[0]["income"].as<std::string>();
            auto total = co_await tr->execSqlCoro(
                "SELECT CAST(? AS DECIMAL(18,2)) + CAST(? AS DECIMAL(18,2)) AS amount",
                principal, income);
            const std::string amount = total[0]["amount"].as<std::string>();

            std::string txnNo, txnTime;
            const int64_t txnId = co_await insertTxn(
                tr, userId, "WM_REDEEM", amount, o["order_no"].as<std::string>(),
                "理财到期兑付", "理财到期本息赎回", txnNo, txnTime);

            if (!decimal::isZero(income)) {
                co_await tr->execSqlCoro(
                    "INSERT INTO wealth_income(order_id, accrual_date, amount, status, txn_id, paid_at) "
                    "VALUES(?, CURDATE(), ?, 'PAID', ?, NOW(3))",
                    orderId, income, txnId);
            }
            if (!co_await db::creditAccount(tr, accountId, amount))
                throw db::BizFail{err::kInternalError, "入账失败"};
            const std::string balAfter = co_await db::balanceOf(tr, accountId);
            co_await db::insertFlow(tr, accountId, txnId, "CREDIT", amount, "CNY", balAfter);

            co_await tr->execSqlCoro(
                "UPDATE wealth_order SET status = 'MATURED', actual_income = ? "
                "WHERE order_id = ? AND status = 'CONFIRMED'",
                income, orderId);
            co_await tr->execSqlCoro(
                "UPDATE wealth_order SET status = 'REDEEMED' WHERE order_id = ?", orderId);
            co_await tr->execSqlCoro(
                "UPDATE wealth_position SET status = 'SETTLED' WHERE order_id = ?", orderId);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "WM_REDEEM";
            e.objectType = "WEALTH_ORDER";
            e.objectId = orderPublicId;
            e.afterValue = amount + " CNY（收益 " + income + "）";
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            Json::Value data;
            data["public_id"] = orderPublicId;
            data["order_no"] = o["order_no"].as<std::string>();
            data["txn_no"] = txnNo;
            data["principal"] = principal;
            data["income"] = income;
            data["amount"] = amount;
            data["days"] = days;
            data["status"] = "REDEEMED";
            data["balance_after"] = balAfter;
            data["txn_time"] = txnTime;
            co_return data;
        });
}

// =====================================================================
// 理财收益（已实现 PAID 明细 + 汇总；浮动收益在持仓接口展示）
// =====================================================================
drogon::Task<HttpResponsePtr> wealthIncome(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT o.public_id AS order_public_id, o.order_no, p.product_name, "
            "       DATE_FORMAT(i.accrual_date, '%Y-%m-%d') AS accrual_date, "
            "       i.amount, i.status, "
            "       DATE_FORMAT(i.paid_at, '%Y-%m-%d %H:%i:%s') AS paid_at "
            "FROM wealth_income i "
            "JOIN wealth_order o ON o.order_id = i.order_id "
            "JOIN wealth_product p ON p.product_id = o.product_id "
            "WHERE o.user_id = ? ORDER BY i.income_id DESC LIMIT 100",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["order_public_id"] = row["order_public_id"].as<std::string>();
            item["order_no"] = row["order_no"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["accrual_date"] = row["accrual_date"].as<std::string>();
            item["amount"] = row["amount"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["paid_at"] = row["paid_at"].isNull()
                                  ? Json::Value() : Json::Value(row["paid_at"].as<std::string>());
            list.append(item);
        }
        auto sum = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(i.amount), 0) AS realized "
            "FROM wealth_income i JOIN wealth_order o ON o.order_id = i.order_id "
            "WHERE o.user_id = ? AND i.status = 'PAID'",
            userId);
        Json::Value data;
        data["list"] = list;
        data["realized_total"] = sum[0]["realized"].as<std::string>();
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wealth income db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 基金列表（ACTIVE；最新净值 LEFT JOIN，无净值展示 null）
// =====================================================================
drogon::Task<HttpResponsePtr> listFunds(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT f.fund_code, f.fund_name, f.fund_type, f.risk_level, "
            "       n.unit_nav, DATE_FORMAT(n.nav_date, '%Y-%m-%d') AS nav_date "
            "FROM fund f "
            "LEFT JOIN fund_nav n ON n.fund_id = f.fund_id "
            "  AND n.nav_date = (SELECT MAX(nav_date) FROM fund_nav WHERE fund_id = f.fund_id) "
            "WHERE f.status = 'ACTIVE' ORDER BY f.fund_id");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["fund_code"] = row["fund_code"].as<std::string>();
            item["fund_name"] = row["fund_name"].as<std::string>();
            item["fund_type"] = row["fund_type"].as<std::string>();
            item["risk_level"] = row["risk_level"].as<std::string>();
            item["latest_nav"] = row["unit_nav"].isNull()
                                     ? Json::Value() : Json::Value(row["unit_nav"].as<std::string>());
            item["nav_date"] = row["nav_date"].isNull()
                                   ? Json::Value() : Json::Value(row["nav_date"].as<std::string>());
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fund list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 净值走势（近 N 天，默认 90，最大 365）
// =====================================================================
drogon::Task<HttpResponsePtr> fundNav(const drogon::HttpRequestPtr& req,
                                      const std::string& fundCode)
{
    int64_t days = 90;
    try {
        days = validate::queryInt(req, "days", 90, 1, 365, "天数");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto f = co_await db->execSqlCoro(
            "SELECT fund_id, fund_name FROM fund WHERE fund_code = ?", fundCode);
        if (f.empty())
            co_return failAuto(err::kNotFound, "基金不存在");
        auto rows = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(nav_date, '%Y-%m-%d') AS nav_date, unit_nav "
            "FROM fund_nav WHERE fund_id = ? ORDER BY nav_date DESC LIMIT " +
                std::to_string(days),
            f[0]["fund_id"].as<int64_t>());
        Json::Value list(Json::arrayValue);
        for (auto it = rows.rbegin(); it != rows.rend(); ++it) {
            Json::Value item;
            item["nav_date"] = (*it)["nav_date"].as<std::string>();
            item["unit_nav"] = (*it)["unit_nav"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["fund_code"] = fundCode;
        data["fund_name"] = f[0]["fund_name"].as<std::string>();
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fund nav db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 基金申购/赎回（T+0 模拟即时确认；净值快照；移动加权平均成本；
// 申购：份额=金额/净值 4位截断，舍入差额记录 BR-FUND-01；
// 赎回：到账=份额×净值 2位，已实现收益=到账−份额×均本 BR-FUND-04）
// =====================================================================
drogon::Task<HttpResponsePtr> fundOrder(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string fundCode, accountId, direction, amount, units, tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        fundCode = validate::requireString(body, "fund_code", 1, 16, "基金代码");
        accountId = validate::requireString(body, "account_id", 36, 36, "账户");
        direction = validate::requireEnum(body, "direction", {"SUBSCRIBE", "REDEEM"}, "交易方向");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        if (direction == "SUBSCRIBE") {
            amount = validate::requireString(body, "amount", 1, 20, "申购金额");
            if (!decimal::isPositiveAmount(amount))
                co_return failAuto(err::kAmountInvalid, "金额须为大于 0 的数字，最多两位小数");
        } else {
            units = validate::requireString(body, "units", 1, 24, "赎回份额");
            if (!decimal::isValid(units, 14, 4) || decimal::isZero(units))
                co_return failAuto(err::kBadRequest, "份额须为大于 0 的数字，最多四位小数");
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
    canon["fund_code"] = fundCode;
    canon["account_id"] = accountId;
    canon["direction"] = direction;
    canon["amount"] = amount;
    canon["units"] = units;
    canon["trade_password"] = tradePwd;
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/fund-orders", idemKey, digest, "fund-order",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            auto fr = co_await tr->execSqlCoro(
                "SELECT fund_id, fund_name, status FROM fund WHERE fund_code = ?", fundCode);
            if (fr.empty())
                throw db::BizFail{err::kNotFound, "基金不存在"};
            if (fr[0]["status"].as<std::string>() != "ACTIVE")
                throw db::BizFail{err::kStatusInvalid, "基金已停用，不可交易"};
            const int64_t fundId = fr[0]["fund_id"].as<int64_t>();
            const std::string fundName = fr[0]["fund_name"].as<std::string>();

            // 最新净值（不得晚于业务日期 BR-FUND-03；T+0 以最新已发布净值成交）
            auto nav = co_await tr->execSqlCoro(
                "SELECT unit_nav, DATE_FORMAT(nav_date, '%Y-%m-%d') AS nav_date FROM fund_nav "
                "WHERE fund_id = ? AND nav_date <= CURDATE() ORDER BY nav_date DESC LIMIT 1",
                fundId);
            if (nav.empty())
                throw db::BizFail{err::kQuoteExpired, "该基金暂无可用净值，请等待管理员发布"};
            const std::string navStr = nav[0]["unit_nav"].as<std::string>();

            const std::string orderNo = co_await numbers::bizNo(tr, "FD", "seq_fd", 8);
            const std::string orderPublic = crypto::uuidV4();
            Json::Value data;
            data["public_id"] = orderPublic;
            data["order_no"] = orderNo;
            data["fund_code"] = fundCode;
            data["fund_name"] = fundName;
            data["direction"] = direction;
            data["nav_snapshot"] = navStr;
            data["nav_date"] = nav[0]["nav_date"].as<std::string>();

            if (direction == "SUBSCRIBE") {
                // 起购 1000 / 追加 1 元 / 单笔上限 100 万（BR-FUND-01）
                auto pos0 = co_await tr->execSqlCoro(
                    "SELECT units FROM fund_position WHERE user_id = ? AND fund_id = ? FOR UPDATE",
                    userId, fundId);
                const bool firstBuy = pos0.empty() ||
                                      decimal::isZero(pos0[0]["units"].as<std::string>());
                auto range = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,2)) >= ?) AS ge_min, "
                    "       (CAST(? AS DECIMAL(18,2)) <= 1000000) AS le_max",
                    amount, firstBuy ? "1000" : "1", amount);
                if (range[0]["ge_min"].as<int>() == 0)
                    throw db::BizFail{err::kAmountInvalid,
                                      firstBuy ? "首次申购最低 1000 元" : "追加申购最低 1 元"};
                if (range[0]["le_max"].as<int>() == 0)
                    throw db::BizFail{err::kLimitExceeded, "单笔申购上限 1000000 元"};

                const auto payer = co_await lockPayer(tr, userId, accountId, amount, tradePwd);

                // 份额 = TRUNCATE(金额/净值, 4)；舍入差额 = 金额 − 份额×净值（BR-FUND-01）
                auto calc = co_await tr->execSqlCoro(
                    "SELECT TRUNCATE(CAST(? AS DECIMAL(18,2)) / CAST(? AS DECIMAL(18,6)), 4) AS u, "
                    "       CAST(? AS DECIMAL(18,2)) "
                    "         - TRUNCATE(CAST(? AS DECIMAL(18,2)) / CAST(? AS DECIMAL(18,6)), 4) "
                    "           * CAST(? AS DECIMAL(18,6)) AS diff",
                    amount, navStr, amount, amount, navStr, navStr);
                const std::string u = calc[0]["u"].as<std::string>();
                const std::string diff = calc[0]["diff"].as<std::string>();
                if (decimal::isZero(u))
                    throw db::BizFail{err::kAmountInvalid, "金额过小，不足以确认最小份额 0.0001"};

                std::string txnNo, txnTime;
                const int64_t txnId = co_await insertTxn(
                    tr, userId, "FUND_SUB", amount, orderNo, fundName, "基金申购", txnNo, txnTime);

                co_await tr->execSqlCoro(
                    "INSERT INTO fund_order(public_id, order_no, user_id, fund_id, account_id, "
                    "direction, amount, units, nav_snapshot, rounding_diff, status, txn_id) "
                    "VALUES(?, ?, ?, ?, ?, 'SUBSCRIBE', ?, ?, ?, ?, 'CONFIRMED', ?)",
                    orderPublic, orderNo, userId, fundId, payer.accountId,
                    amount, u, navStr, diff, txnId);

                // 持仓移动加权平均：new_avg=(旧份额×旧均本+金额)/(旧份额+新份额)
                co_await tr->execSqlCoro(
                    "INSERT INTO fund_position(user_id, fund_id, units, avg_cost, status) "
                    "VALUES(?, ?, ?, ?, 'HOLDING') "
                    "ON DUPLICATE KEY UPDATE "
                    "avg_cost = (units * avg_cost + CAST(? AS DECIMAL(18,2))) "
                    "           / (units + CAST(? AS DECIMAL(18,4))), "
                    "units = units + CAST(? AS DECIMAL(18,4)), status = 'HOLDING'",
                    userId, fundId, u, navStr, amount, u, u);

                if (!co_await db::debitAccount(tr, payer.accountId, amount))
                    throw db::BizFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
                const std::string balAfter = co_await db::balanceOf(tr, payer.accountId);
                co_await db::insertFlow(tr, payer.accountId, txnId, "DEBIT", amount, "CNY", balAfter);

                data["amount"] = amount;
                data["units"] = u;
                data["rounding_diff"] = diff;
                data["status"] = "CONFIRMED";
                data["balance_after"] = balAfter;
                data["txn_no"] = txnNo;
                data["txn_time"] = txnTime;
            } else {
                // 赎回：最小 0.0001 份（BR-FUND-02）；持仓行锁 + 份额守卫
                auto minOk = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,4)) >= 0.0001) AS ok", units);
                if (minOk[0]["ok"].as<int>() == 0)
                    throw db::BizFail{err::kBadRequest, "最小赎回份额 0.0001"};
                auto pos = co_await tr->execSqlCoro(
                    "SELECT position_id, units, avg_cost FROM fund_position "
                    "WHERE user_id = ? AND fund_id = ? AND status = 'HOLDING' FOR UPDATE",
                    userId, fundId);
                if (pos.empty())
                    throw db::BizFail{err::kBalanceInsufficient, "无该基金持仓"};
                auto enough = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,4)) <= units) AS ok FROM fund_position "
                    "WHERE position_id = ?",
                    units, pos[0]["position_id"].as<int64_t>());
                if (enough[0]["ok"].as<int>() == 0)
                    throw db::BizFail{err::kBalanceInsufficient, "赎回份额超过持仓"};

                auto ar = co_await tr->execSqlCoro(
                    "SELECT account_id, currency_code FROM bank_account "
                    "WHERE public_id = ? AND user_id = ?",
                    accountId, userId);
                if (ar.empty())
                    throw db::BizFail{err::kForbidden, "入账账户不存在或不属于本人"};
                if (ar[0]["currency_code"].as<std::string>() != "CNY")
                    throw db::BizFail{err::kBadRequest, "该业务仅支持人民币账户"};
                const int64_t accId = ar[0]["account_id"].as<int64_t>();
                co_await assertPayeeUsable(tr, accId);
                co_await db::checkTradePwd(tr, userId, tradePwd);

                // 到账 = ROUND(份额×净值,2)；已实现 = 到账 − ROUND(份额×均本,2)
                auto calc = co_await tr->execSqlCoro(
                    "SELECT ROUND(CAST(? AS DECIMAL(18,4)) * CAST(? AS DECIMAL(18,6)), 2) AS amount, "
                    "       ROUND(CAST(? AS DECIMAL(18,4)) * CAST(? AS DECIMAL(18,6)), 2) "
                    "         - ROUND(CAST(? AS DECIMAL(18,4)) * CAST(? AS DECIMAL(18,6)), 2) AS realized",
                    units, navStr, units, navStr, units,
                    pos[0]["avg_cost"].as<std::string>());
                const std::string amountOut = calc[0]["amount"].as<std::string>();
                const std::string realized = calc[0]["realized"].as<std::string>();
                if (decimal::isZero(amountOut))
                    throw db::BizFail{err::kAmountInvalid, "赎回金额过小"};

                std::string txnNo, txnTime;
                const int64_t txnId = co_await insertTxn(
                    tr, userId, "FUND_REDEEM", amountOut, orderNo, fundName, "基金赎回", txnNo, txnTime);

                co_await tr->execSqlCoro(
                    "INSERT INTO fund_order(public_id, order_no, user_id, fund_id, account_id, "
                    "direction, amount, units, nav_snapshot, realized_income, status, txn_id) "
                    "VALUES(?, ?, ?, ?, ?, 'REDEEM', ?, ?, ?, ?, 'REDEEMED', ?)",
                    orderPublic, orderNo, userId, fundId, accId,
                    amountOut, units, navStr, realized, txnId);

                // <0.0001 视为清仓（DI-12）；均本保持不变（移动加权口径）
                co_await tr->execSqlCoro(
                    "UPDATE fund_position SET "
                    "units = CASE WHEN units - CAST(? AS DECIMAL(18,4)) < 0.0001 THEN 0 "
                    "        ELSE units - CAST(? AS DECIMAL(18,4)) END, "
                    "status = CASE WHEN units - CAST(? AS DECIMAL(18,4)) < 0.0001 THEN 'CLOSED' "
                    "         ELSE 'HOLDING' END "
                    "WHERE position_id = ?",
                    units, units, units, pos[0]["position_id"].as<int64_t>());

                if (!co_await db::creditAccount(tr, accId, amountOut))
                    throw db::BizFail{err::kInternalError, "入账失败"};
                const std::string balAfter = co_await db::balanceOf(tr, accId);
                co_await db::insertFlow(tr, accId, txnId, "CREDIT", amountOut, "CNY", balAfter);

                data["amount"] = amountOut;
                data["units"] = units;
                data["realized_income"] = realized;
                data["status"] = "REDEEMED";
                data["balance_after"] = balAfter;
                data["txn_no"] = txnNo;
                data["txn_time"] = txnTime;
            }

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = direction == "SUBSCRIBE" ? "FUND_SUB" : "FUND_REDEEM";
            e.objectType = "FUND_ORDER";
            e.objectId = orderPublic;
            e.afterValue = fundCode + " " + direction + " @" + navStr;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);
            co_return data;
        });
}

// =====================================================================
// 基金持仓（浮动收益 = (最新净值−均本)×份额；市值 = 份额×最新净值）
// =====================================================================
drogon::Task<HttpResponsePtr> fundPositions(const drogon::HttpRequestPtr& req)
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
            "SELECT COUNT(*) AS n FROM fund_position "
            "WHERE user_id = ? AND (status = ? OR ? = '')",
            userId, status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT p.position_id, f.fund_code, f.fund_name, p.units, p.avg_cost, p.status, "
            "       n.unit_nav, DATE_FORMAT(n.nav_date, '%Y-%m-%d') AS nav_date, "
            "       ROUND(p.units * n.unit_nav, 2) AS market_value, "
            "       ROUND((n.unit_nav - p.avg_cost) * p.units, 2) AS floating_income "
            "FROM fund_position p "
            "JOIN fund f ON f.fund_id = p.fund_id "
            "LEFT JOIN fund_nav n ON n.fund_id = p.fund_id "
            "  AND n.nav_date = (SELECT MAX(nav_date) FROM fund_nav WHERE fund_id = p.fund_id) "
            "WHERE p.user_id = ? AND (p.status = ? OR ? = '') "
            "ORDER BY p.position_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["fund_code"] = row["fund_code"].as<std::string>();
            item["fund_name"] = row["fund_name"].as<std::string>();
            item["units"] = row["units"].as<std::string>();
            item["avg_cost"] = row["avg_cost"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["latest_nav"] = row["unit_nav"].isNull()
                                     ? Json::Value() : Json::Value(row["unit_nav"].as<std::string>());
            item["nav_date"] = row["nav_date"].isNull()
                                   ? Json::Value() : Json::Value(row["nav_date"].as<std::string>());
            item["market_value"] = row["market_value"].isNull()
                                       ? Json::Value() : Json::Value(row["market_value"].as<std::string>());
            item["floating_income"] = row["floating_income"].isNull()
                                          ? Json::Value() : Json::Value(row["floating_income"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fund positions db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 基金订单（分页 + direction 筛选）
// =====================================================================
drogon::Task<HttpResponsePtr> fundOrders(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string direction;
    try {
        pg = Paging::fromRequest(req);
        direction = validate::queryEnum(req, "direction", {"SUBSCRIBE", "REDEEM"}, "方向筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM fund_order "
            "WHERE user_id = ? AND (direction = ? OR ? = '')",
            userId, direction, direction);
        auto rows = co_await db->execSqlCoro(
            "SELECT o.public_id, o.order_no, f.fund_code, f.fund_name, o.direction, "
            "       o.amount, o.units, o.nav_snapshot, o.rounding_diff, o.realized_income, "
            "       o.status, DATE_FORMAT(o.created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM fund_order o JOIN fund f ON f.fund_id = o.fund_id "
            "WHERE o.user_id = ? AND (o.direction = ? OR ? = '') "
            "ORDER BY o.order_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, direction, direction);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["order_no"] = row["order_no"].as<std::string>();
            item["fund_code"] = row["fund_code"].as<std::string>();
            item["fund_name"] = row["fund_name"].as<std::string>();
            item["direction"] = row["direction"].as<std::string>();
            item["amount"] = row["amount"].isNull()
                                 ? Json::Value() : Json::Value(row["amount"].as<std::string>());
            item["units"] = row["units"].isNull()
                                ? Json::Value() : Json::Value(row["units"].as<std::string>());
            item["nav_snapshot"] = row["nav_snapshot"].as<std::string>();
            item["rounding_diff"] = row["rounding_diff"].isNull()
                                        ? Json::Value() : Json::Value(row["rounding_diff"].as<std::string>());
            item["realized_income"] = row["realized_income"].isNull()
                                          ? Json::Value() : Json::Value(row["realized_income"].as<std::string>());
            item["status"] = row["status"].as<std::string>();
            item["created_at"] = row["created_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fund orders db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理端：理财产品 CRUD（上下架；调收益只影响新订单）
// =====================================================================
drogon::Task<HttpResponsePtr> adminWealthProducts(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status", {"ON_SALE", "OFF_SALE"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM wealth_product WHERE (status = ? OR ? = '')",
            status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, product_name, risk_level, term_days, annual_yield, "
            "       min_amount, early_redeem_enabled, status "
            "FROM wealth_product WHERE (status = ? OR ? = '') "
            "ORDER BY product_id LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["risk_level"] = row["risk_level"].as<std::string>();
            item["term_days"] = row["term_days"].as<int>();
            item["annual_yield"] = row["annual_yield"].as<std::string>();
            item["min_amount"] = row["min_amount"].as<std::string>();
            item["early_redeem_enabled"] = row["early_redeem_enabled"].as<int>() != 0;
            item["status"] = row["status"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin wealth product db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> createWealthProduct(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, risk, yield, minAmount;
    int termDays = 0;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::requireString(body, "product_name", 1, 64, "产品名称");
        risk = validate::requireEnum(body, "risk_level", {"R1", "R2", "R3"}, "风险等级");
        if (!body["term_days"].isInt())
            co_return failAuto(err::kBadRequest, "期限（天）须为整数");
        termDays = body["term_days"].asInt();
        if (termDays <= 0 || termDays > 3650)
            co_return failAuto(err::kBadRequest, "期限须在 1–3650 天之间");
        yield = validate::requireString(body, "annual_yield", 1, 12, "预期年化");
        minAmount = validate::requireString(body, "min_amount", 1, 20, "起购金额");
        if (!decimal::isValid(yield, 3, 6) || decimal::isZero(yield))
            co_return failAuto(err::kBadRequest, "预期年化须为大于 0 的数字（最多 6 位小数）");
        if (!decimal::isPositiveAmount(minAmount))
            co_return failAuto(err::kAmountInvalid, "起购金额须为大于 0 的数字");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto dup = co_await tr->execSqlCoro(
            "SELECT product_id FROM wealth_product WHERE product_name = ?", name);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "同名产品已存在");
        }
        const std::string publicId = crypto::uuidV4();
        co_await tr->execSqlCoro(
            "INSERT INTO wealth_product(public_id, product_name, risk_level, term_days, "
            "annual_yield, min_amount, early_redeem_enabled, status) "
            "VALUES(?, ?, ?, ?, ?, ?, 0, 'ON_SALE')",
            publicId, name, risk, termDays, yield, minAmount);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "WM_PRODUCT_CREATE";
        e.objectType = "WEALTH_PRODUCT";
        e.objectId = publicId;
        e.afterValue = name + " " + risk + " " + std::to_string(termDays) + "天 @" + yield;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["public_id"] = publicId;
        data["status"] = "ON_SALE";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wealth product create db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateWealthProduct(const drogon::HttpRequestPtr& req,
                                                  const std::string& publicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, yield, minAmount, status;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::optionalString(body, "product_name", 64, "产品名称");
        yield = validate::optionalString(body, "annual_yield", 12, "预期年化");
        minAmount = validate::optionalString(body, "min_amount", 20, "起购金额");
        if (body.isMember("status") && !body["status"].isNull())
            status = validate::requireEnum(body, "status", {"ON_SALE", "OFF_SALE"}, "状态");
        if (!yield.empty() && (!decimal::isValid(yield, 3, 6) || decimal::isZero(yield)))
            co_return failAuto(err::kBadRequest, "预期年化须为大于 0 的数字（最多 6 位小数）");
        if (!minAmount.empty() && !decimal::isPositiveAmount(minAmount))
            co_return failAuto(err::kAmountInvalid, "起购金额须为大于 0 的数字");
        if (name.empty() && yield.empty() && minAmount.empty() && status.empty())
            co_return failAuto(err::kBadRequest, "至少提供一项要修改的内容");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT product_id, product_name, annual_yield, status "
            "FROM wealth_product WHERE public_id = ? FOR UPDATE",
            publicId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "产品不存在");
        }
        const std::string oldName = r[0]["product_name"].as<std::string>();
        if (!name.empty() && name != oldName) {
            auto dup = co_await tr->execSqlCoro(
                "SELECT product_id FROM wealth_product WHERE product_name = ? AND public_id <> ?",
                name, publicId);
            if (!dup.empty()) {
                tr->rollback();
                co_return failAuto(err::kConflict, "同名产品已存在");
            }
        }
        const std::string before = oldName + " @" + r[0]["annual_yield"].as<std::string>() +
                                   " " + r[0]["status"].as<std::string>();
        co_await tr->execSqlCoro(
            "UPDATE wealth_product SET "
            "product_name = CASE WHEN ? = '' THEN product_name ELSE ? END, "
            "annual_yield = CASE WHEN ? = '' THEN annual_yield ELSE CAST(? AS DECIMAL(9,6)) END, "
            "min_amount = CASE WHEN ? = '' THEN min_amount ELSE CAST(? AS DECIMAL(18,2)) END, "
            "status = CASE WHEN ? = '' THEN status ELSE ? END "
            "WHERE public_id = ?",
            name, name, yield, yield, minAmount, minAmount, status, status, publicId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "WM_PRODUCT_UPDATE";
        e.objectType = "WEALTH_PRODUCT";
        e.objectId = publicId;
        e.beforeValue = before;
        e.afterValue = (name.empty() ? oldName : name) + " @" +
                       (yield.empty() ? r[0]["annual_yield"].as<std::string>() : yield) + " " +
                       (status.empty() ? r[0]["status"].as<std::string>() : status);
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["public_id"] = publicId;
        data["status"] = status.empty() ? r[0]["status"].as<std::string>() : status;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "wealth product update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理端：基金 CRUD + 净值发布（重复发布拒绝；更正走 correction=true 留痕）
// =====================================================================
drogon::Task<HttpResponsePtr> adminFunds(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status", {"ACTIVE", "DISABLED"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM fund WHERE (status = ? OR ? = '')",
            status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT f.fund_code, f.fund_name, f.fund_type, f.risk_level, f.status, "
            "       n.unit_nav, DATE_FORMAT(n.nav_date, '%Y-%m-%d') AS nav_date "
            "FROM fund f "
            "LEFT JOIN fund_nav n ON n.fund_id = f.fund_id "
            "  AND n.nav_date = (SELECT MAX(nav_date) FROM fund_nav WHERE fund_id = f.fund_id) "
            "WHERE (f.status = ? OR ? = '') "
            "ORDER BY f.fund_id LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["fund_code"] = row["fund_code"].as<std::string>();
            item["fund_name"] = row["fund_name"].as<std::string>();
            item["fund_type"] = row["fund_type"].as<std::string>();
            item["risk_level"] = row["risk_level"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["latest_nav"] = row["unit_nav"].isNull()
                                     ? Json::Value() : Json::Value(row["unit_nav"].as<std::string>());
            item["nav_date"] = row["nav_date"].isNull()
                                   ? Json::Value() : Json::Value(row["nav_date"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin fund list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> createFund(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string code, name, type, risk;
    try {
        const auto& body = validate::jsonObject(req);
        code = validate::requireString(body, "fund_code", 1, 16, "基金代码");
        name = validate::requireString(body, "fund_name", 1, 64, "基金名称");
        type = validate::requireString(body, "fund_type", 1, 32, "基金类型");
        risk = validate::requireEnum(body, "risk_level", {"R1", "R2", "R3", "R4", "R5"}, "风险等级");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto dup = co_await tr->execSqlCoro(
            "SELECT fund_id FROM fund WHERE fund_code = ?", code);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "基金代码已存在");
        }
        co_await tr->execSqlCoro(
            "INSERT INTO fund(fund_code, fund_name, fund_type, risk_level, status) "
            "VALUES(?, ?, ?, ?, 'ACTIVE')",
            code, name, type, risk);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "FUND_CREATE";
        e.objectType = "FUND";
        e.objectId = code;
        e.afterValue = name + "/" + type + "/" + risk;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["fund_code"] = code;
        data["status"] = "ACTIVE";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fund create db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateFund(const drogon::HttpRequestPtr& req,
                                         const std::string& fundCode)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, status;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::optionalString(body, "fund_name", 64, "基金名称");
        if (body.isMember("status") && !body["status"].isNull())
            status = validate::requireEnum(body, "status", {"ACTIVE", "DISABLED"}, "状态");
        if (name.empty() && status.empty())
            co_return failAuto(err::kBadRequest, "至少提供一项要修改的内容");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT fund_id, fund_name, status FROM fund WHERE fund_code = ? FOR UPDATE",
            fundCode);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "基金不存在");
        }
        const std::string before = r[0]["fund_name"].as<std::string>() + "/" +
                                   r[0]["status"].as<std::string>();
        co_await tr->execSqlCoro(
            "UPDATE fund SET "
            "fund_name = CASE WHEN ? = '' THEN fund_name ELSE ? END, "
            "status = CASE WHEN ? = '' THEN status ELSE ? END "
            "WHERE fund_code = ?",
            name, name, status, status, fundCode);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "FUND_UPDATE";
        e.objectType = "FUND";
        e.objectId = fundCode;
        e.beforeValue = before;
        e.afterValue = (name.empty() ? r[0]["fund_name"].as<std::string>() : name) + "/" +
                       (status.empty() ? r[0]["status"].as<std::string>() : status);
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["fund_code"] = fundCode;
        data["status"] = status.empty() ? r[0]["status"].as<std::string>() : status;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fund update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> publishNav(const drogon::HttpRequestPtr& req,
                                         const std::string& fundCode)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string navDate, unitNav;
    bool correction = false;
    try {
        const auto& body = validate::jsonObject(req);
        navDate = validate::requireString(body, "nav_date", 10, 10, "净值日期");
        unitNav = validate::requireString(body, "unit_nav", 1, 20, "单位净值");
        if (body.isMember("correction") && body["correction"].isBool())
            correction = body["correction"].asBool();
        if (navDate.size() != 10 || navDate[4] != '-' || navDate[7] != '-')
            co_return failAuto(err::kBadRequest, "净值日期格式须为 YYYY-MM-DD");
        if (!decimal::isValid(unitNav, 12, 6) || decimal::isZero(unitNav))
            co_return failAuto(err::kBadRequest, "单位净值须为大于 0 的数字（最多 6 位小数）");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto f = co_await tr->execSqlCoro(
            "SELECT fund_id FROM fund WHERE fund_code = ?", fundCode);
        if (f.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "基金不存在");
        }
        const int64_t fundId = f[0]["fund_id"].as<int64_t>();
        // 日期合法性应用层判定（MariaDB STR_TO_DATE 对 2026-02-30 原样保留，实测）
        {
            bool dateOk = navDate.size() == 10 && navDate[4] == '-' && navDate[7] == '-';
            if (dateOk) {
                for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
                    if (navDate[i] < '0' || navDate[i] > '9') dateOk = false;
            }
            if (dateOk) {
                const int yr = std::stoi(navDate.substr(0, 4));
                const int mo = std::stoi(navDate.substr(5, 2));
                const int dy = std::stoi(navDate.substr(8, 2));
                static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
                if (mo < 1 || mo > 12 || dy < 1) dateOk = false;
                else {
                    int maxDay = kDays[mo - 1];
                    if (mo == 2 && ((yr % 4 == 0 && yr % 100 != 0) || yr % 400 == 0)) maxDay = 29;
                    if (dy > maxDay) dateOk = false;
                }
            }
            if (!dateOk) {
                tr->rollback();
                co_return failAuto(err::kBadRequest, "净值日期不是有效日期");
            }
        }
        auto dv2 = co_await tr->execSqlCoro(
            "SELECT (STR_TO_DATE(?, '%Y-%m-%d') <= CURDATE()) AS ok", navDate);
        if (dv2[0]["ok"].as<int>() == 0) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, "净值日期不得晚于今天（BR-FUND-03）");
        }
        auto exist = co_await tr->execSqlCoro(
            "SELECT nav_id, unit_nav FROM fund_nav WHERE fund_id = ? AND nav_date = ? FOR UPDATE",
            fundId, navDate);
        std::string before;
        if (!exist.empty()) {
            if (!correction) {
                tr->rollback();
                co_return failAuto(err::kConflict,
                                   "该日期净值已发布，如需更正请携带 correction=true（留痕审计）");
            }
            before = exist[0]["unit_nav"].as<std::string>();
            co_await tr->execSqlCoro(
                "UPDATE fund_nav SET unit_nav = CAST(? AS DECIMAL(18,6)), published_by = ?, "
                "published_at = NOW(3) WHERE nav_id = ?",
                unitNav, operatorId, exist[0]["nav_id"].as<int64_t>());
        } else {
            co_await tr->execSqlCoro(
                "INSERT INTO fund_nav(fund_id, nav_date, unit_nav, published_by, published_at) "
                "VALUES(?, ?, ?, ?, NOW(3))",
                fundId, navDate, unitNav, operatorId);
        }
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = correction && !before.empty() ? "FUND_NAV_CORRECT" : "FUND_NAV_PUBLISH";
        e.objectType = "FUND_NAV";
        e.objectId = fundCode + ":" + navDate;
        e.beforeValue = before;
        e.afterValue = unitNav;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["fund_code"] = fundCode;
        data["nav_date"] = navDate;
        data["unit_nav"] = unitNav;
        data["corrected"] = !before.empty();
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fund nav publish db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::invest