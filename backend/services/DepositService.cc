#include "services/DepositService.h"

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

namespace bank::deposit {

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

// 支取公共体：early=true 按活期利率（BR-DEP-03），否则到期支取按合同利率。
// 幂等：interest_record.biz_key（DE:/DM:{contract}）唯一 + 合同状态守卫。
drogon::Task<Json::Value> settleBody(
    const drogon::HttpRequestPtr& req,
    const std::shared_ptr<Transaction>& tr,
    int64_t userId, const std::string& publicId, bool early)
{
    auto cr = co_await tr->execSqlCoro(
        "SELECT contract_id, contract_no, user_id, account_id, principal, "
        "       annual_rate_snapshot, start_date, maturity_date, status "
        "FROM deposit_contract WHERE public_id = ? FOR UPDATE",
        publicId);
    if (cr.empty() || cr[0]["user_id"].as<int64_t>() != userId)
        throw db::BizFail{err::kForbidden, "存款合同不存在或不属于本人"};
    const auto c = cr[0];
    const int64_t contractId = c["contract_id"].as<int64_t>();
    const int64_t accountId = c["account_id"].as<int64_t>();
    const std::string status = c["status"].as<std::string>();
    if (status != "ACTIVE")
        throw db::BizFail{err::kStatusInvalid, "合同已结清或已支取，不可重复操作"};

    // 到期支取须已到到期日（含顺延口径：maturity_date 已按工作日历落库）
    if (!early) {
        auto due = co_await tr->execSqlCoro(
            "SELECT (maturity_date <= CURDATE()) AS ok FROM deposit_contract WHERE contract_id = ?",
            contractId);
        if (due[0]["ok"].as<int>() == 0)
            throw db::BizFail{err::kStatusInvalid,
                              "尚未到期（到期日 " + c["maturity_date"].as<std::string>() +
                                  "），如需提前支取请使用提前支取（按活期利率计息）"};
    }

    // 幂等双保险：同合同同类型利息记录已存在 → 拒绝（正常由状态守卫先拦）
    const std::string bizKey = (early ? "DE:" : "DM:") + std::to_string(contractId);
    auto ir = co_await tr->execSqlCoro(
        "SELECT record_id FROM interest_record WHERE biz_key = ? AND status <> 'FAILED'",
        bizKey);
    if (!ir.empty())
        throw db::BizFail{err::kConflict, "该合同已支付过利息，不可重复支取"};

    const auto locks = co_await db::lockAccountsForUpdate(tr, {accountId});
    if (locks.empty())
        throw db::BizFail{err::kStatusInvalid, "入账账户状态已变化，请刷新后重试"};
    const std::string accStatus = locks[0]["status"].as<std::string>();
    // LOST/FROZEN 允许转入（B5 口径）；CLOSED 拒绝
    if (accStatus == "CLOSED")
        throw db::BizFail{err::kStatusInvalid, "入账账户已销户，无法支取入账"};

    const std::string principal = c["principal"].as<std::string>();
    std::string rate;
    if (early) {
        rate = co_await ConfigService::instance().getString(
            "demand_deposit.annual_rate", "0.002000");
        if (!decimal::isValid(rate, 3, 6))
            rate = "0.002000";
    } else {
        rate = c["annual_rate_snapshot"].as<std::string>();
    }

    // 利息 = 本金 × 利率 × 实际天数 / 365（算头不算尾；SQL DECIMAL，AGENTS §4）
    auto calc = co_await tr->execSqlCoro(
        "SELECT DATEDIFF(CURDATE(), ?) AS days, "
        "       ROUND(CAST(? AS DECIMAL(18,2)) * CAST(? AS DECIMAL(9,6)) "
        "             * DATEDIFF(CURDATE(), ?) / 365, 2) AS interest",
        c["start_date"].as<std::string>(), principal, rate,
        c["start_date"].as<std::string>());
    const int days = calc[0]["days"].as<int>();
    std::string interest = calc[0]["interest"].as<std::string>();
    if (days < 0)
        throw db::BizFail{err::kStatusInvalid, "起息日晚于当前日期，无法计息"};
    // 当日存入当日支取：0 利息（interest_record CHECK>0 → 不落利息行，只退本金）
    const bool hasInterest = !decimal::isZero(interest);
    if (!hasInterest) interest = "0.00";
    auto total = co_await tr->execSqlCoro(
        "SELECT CAST(? AS DECIMAL(18,2)) + CAST(? AS DECIMAL(18,2)) AS amount",
        principal, interest);
    const std::string amount = total[0]["amount"].as<std::string>();

    const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
    const std::string txnPublic = crypto::uuidV4();
    co_await tr->execSqlCoro(
        "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, currency_code, "
        "status, biz_order_no, remark, txn_time) "
        "VALUES(?, ?, ?, 'DEPOSIT_OUT', ?, 'CNY', 'SUCCESS', ?, ?, NOW(3))",
        txnPublic, txnNo, userId, amount, c["contract_no"].as<std::string>(),
        early ? "定期存款提前支取（活期利率）" : "定期存款到期支取");
    const auto tid = co_await tr->execSqlCoro(
        "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
        "FROM `transaction` WHERE public_id = ?",
        txnPublic);
    const int64_t txnId = tid[0]["txn_id"].as<int64_t>();

    if (hasInterest) {
        co_await tr->execSqlCoro(
            "INSERT INTO interest_record(biz_key, account_id, contract_id, interest_type, "
            "period_start, period_end, rate, days, interest_amount, status, txn_id, posted_at) "
            "VALUES(?, ?, ?, ?, ?, CURDATE(), ?, ?, ?, 'POSTED', ?, NOW(3))",
            bizKey, accountId, contractId,
            early ? "DEPOSIT_EARLY" : "DEPOSIT_MATURITY",
            c["start_date"].as<std::string>(), rate, days, interest, txnId);
    }

    if (!co_await db::creditAccount(tr, accountId, amount))
        throw db::BizFail{err::kInternalError, "入账失败"};
    const std::string balAfter = co_await db::balanceOf(tr, accountId);
    co_await db::insertFlow(tr, accountId, txnId, "CREDIT", amount, "CNY", balAfter);

    // 13.1 两步迁移：ACTIVE→MATURED→CLOSED（到期）/ ACTIVE→EARLY_WITHDRAWN→CLOSED（提前）
    // 表 CHECK 允许 EARLY_WITHDRAWN；MATURED 为到期中间态（与 SP 口径一致）
    co_await tr->execSqlCoro(
        "UPDATE deposit_contract SET status = ? WHERE contract_id = ? AND status = 'ACTIVE'",
        early ? "EARLY_WITHDRAWN" : "MATURED", contractId);
    co_await tr->execSqlCoro(
        "UPDATE deposit_contract SET status = 'CLOSED', settled_at = NOW(3) "
        "WHERE contract_id = ?",
        contractId);

    audit::Entry e;
    e.operatorId = userId;
    e.operatorRole = "USER";
    e.actionType = early ? "DEPOSIT_EARLY_WITHDRAW" : "DEPOSIT_WITHDRAW";
    e.objectType = "DEPOSIT_CONTRACT";
    e.objectId = publicId;
    e.afterValue = amount + " CNY（利息 " + interest + "）";
    e.requestId = attrStr(req, "requestId");
    e.ipAddress = auth::clientIp(req);
    e.result = "SUCCESS";
    co_await audit::write(tr, e);

    Json::Value data;
    data["public_id"] = publicId;
    data["contract_no"] = c["contract_no"].as<std::string>();
    data["txn_no"] = txnNo;
    data["principal"] = principal;
    data["interest"] = interest;
    data["amount"] = amount;
    data["rate"] = rate;
    data["days"] = days;
    data["status"] = early ? "EARLY_WITHDRAWN" : "CLOSED";
    data["balance_after"] = balAfter;
    data["txn_time"] = tid[0]["t"].as<std::string>();
    co_return data;
}

}  // namespace

// =====================================================================
// 产品列表（用户侧 ACTIVE；定期仅 CNY）
// =====================================================================
drogon::Task<HttpResponsePtr> listProducts(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, product_name, term_months, annual_rate, min_amount, currency_code "
            "FROM deposit_product WHERE status = 'ACTIVE' ORDER BY term_months");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["term_months"] = row["term_months"].as<int>();
            item["annual_rate"] = row["annual_rate"].as<std::string>();
            item["min_amount"] = row["min_amount"].as<std::string>();
            item["currency_code"] = row["currency_code"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "deposit product list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 定期存入（幂等资金写；起存金额/产品状态/账户状态/余额；利率快照 BR-DEP-06）
// 到期日 = 起息日 + term_months；顺延至下一工作日（BR-DEP-05，workday_calendar）
// =====================================================================
drogon::Task<HttpResponsePtr> openDeposit(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string productId, accountId, amount, tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        productId = validate::requireString(body, "product_id", 36, 36, "存款产品");
        accountId = validate::requireString(body, "account_id", 36, 36, "扣款账户");
        amount = validate::requireString(body, "amount", 1, 20, "存入金额");
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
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
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/deposits", idemKey, digest, "deposit-open",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            auto pr = co_await tr->execSqlCoro(
                "SELECT product_id, product_name, term_months, annual_rate, min_amount, status "
                "FROM deposit_product WHERE public_id = ?",
                productId);
            if (pr.empty())
                throw db::BizFail{err::kNotFound, "存款产品不存在"};
            if (pr[0]["status"].as<std::string>() != "ACTIVE")
                throw db::BizFail{err::kStatusInvalid, "产品已停用，不可新购"};
            const int64_t prodId = pr[0]["product_id"].as<int64_t>();
            const int termMonths = pr[0]["term_months"].as<int>();
            const std::string rate = pr[0]["annual_rate"].as<std::string>();

            auto minOk = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) >= CAST(? AS DECIMAL(18,2))) AS ok",
                amount, pr[0]["min_amount"].as<std::string>());
            if (minOk[0]["ok"].as<int>() == 0)
                throw db::BizFail{err::kAmountInvalid,
                                  "低于起存金额 " + pr[0]["min_amount"].as<std::string>() + " 元"};

            auto ar = co_await tr->execSqlCoro(
                "SELECT account_id, currency_code FROM bank_account "
                "WHERE public_id = ? AND user_id = ?",
                accountId, userId);
            if (ar.empty())
                throw db::BizFail{err::kForbidden, "扣款账户不存在或不属于本人"};
            if (ar[0]["currency_code"].as<std::string>() != "CNY")
                throw db::BizFail{err::kBadRequest, "定期存款仅支持人民币账户"};
            const int64_t accId = ar[0]["account_id"].as<int64_t>();

            const auto locks = co_await db::lockAccountsForUpdate(tr, {accId});
            if (locks.empty())
                throw db::BizFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
            if (locks[0]["status"].as<std::string>() != "ACTIVE")
                throw db::BizFail{err::kStatusInvalid, "账户非正常状态，无法存入定期"};

            co_await db::checkTradePwd(tr, userId, tradePwd);

            auto bal = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) <= balance - frozen_amount) AS ok "
                "FROM bank_account WHERE account_id = ?",
                amount, accId);
            if (bal[0]["ok"].as<int>() == 0)
                throw db::BizFail{err::kBalanceInsufficient, "可用余额不足"};

            // 到期日：+N 月后顺延至工作日（BR-DEP-05；日历缺行时按周末兜底）
            auto dates = co_await tr->execSqlCoro(
                "SELECT DATE_FORMAT(CURDATE(), '%Y-%m-%d') AS start_date, "
                "       DATE_FORMAT(DATE_ADD(CURDATE(), INTERVAL ? MONTH), '%Y-%m-%d') AS raw_maturity",
                termMonths);
            const std::string rawMaturity = dates[0]["raw_maturity"].as<std::string>();
            auto wd = co_await tr->execSqlCoro(
                "SELECT DATE_FORMAT(MIN(cal_date), '%Y-%m-%d') AS d FROM workday_calendar "
                "WHERE cal_date >= ? AND is_workday = 1",
                rawMaturity);
            const std::string maturity = wd[0]["d"].isNull() ? rawMaturity
                                                             : wd[0]["d"].as<std::string>();

            const std::string contractNo = co_await numbers::bizNo(tr, "DEP", "seq_dep", 8);
            const std::string contractPublic = crypto::uuidV4();
            const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
            const std::string txnPublic = crypto::uuidV4();

            co_await tr->execSqlCoro(
                "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, currency_code, "
                "status, biz_order_no, counterparty_snapshot, remark, txn_time) "
                "VALUES(?, ?, ?, 'DEPOSIT_IN', ?, 'CNY', 'SUCCESS', ?, ?, '定期存款存入', NOW(3))",
                txnPublic, txnNo, userId, amount, contractNo, pr[0]["product_name"].as<std::string>());
            const auto tid = co_await tr->execSqlCoro(
                "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
                "FROM `transaction` WHERE public_id = ?",
                txnPublic);
            const int64_t txnId = tid[0]["txn_id"].as<int64_t>();

            co_await tr->execSqlCoro(
                "INSERT INTO deposit_contract(public_id, contract_no, user_id, account_id, product_id, "
                "principal, annual_rate_snapshot, term_months_snapshot, start_date, maturity_date, "
                "early_rate_snapshot, status) "
                "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                "  (SELECT CAST(config_value AS DECIMAL(9,6)) FROM system_config "
                "    WHERE config_key = 'demand_deposit.annual_rate'), 'ACTIVE')",
                contractPublic, contractNo, userId, accId, prodId,
                amount, rate, termMonths,
                dates[0]["start_date"].as<std::string>(), maturity);

            if (!co_await db::debitAccount(tr, accId, amount))
                throw db::BizFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
            const std::string balAfter = co_await db::balanceOf(tr, accId);
            co_await db::insertFlow(tr, accId, txnId, "DEBIT", amount, "CNY", balAfter);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "DEPOSIT_OPEN";
            e.objectType = "DEPOSIT_CONTRACT";
            e.objectId = contractPublic;
            e.afterValue = amount + " CNY " + std::to_string(termMonths) + "个月 @" + rate;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            Json::Value data;
            data["public_id"] = contractPublic;
            data["contract_no"] = contractNo;
            data["txn_no"] = txnNo;
            data["product_name"] = pr[0]["product_name"].as<std::string>();
            data["principal"] = amount;
            data["annual_rate"] = rate;
            data["term_months"] = termMonths;
            data["start_date"] = dates[0]["start_date"].as<std::string>();
            data["maturity_date"] = maturity;
            data["status"] = "ACTIVE";
            data["balance_after"] = balAfter;
            data["txn_time"] = tid[0]["t"].as<std::string>();
            co_return data;
        });
}

// =====================================================================
// 本人合同列表（分页 + status 筛选；预计到期利息 SQL 计算展示）
// =====================================================================
drogon::Task<HttpResponsePtr> listContracts(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status",
                                     {"ACTIVE", "MATURED", "EARLY_WITHDRAWN", "CLOSED"},
                                     "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM deposit_contract "
            "WHERE user_id = ? AND (status = ? OR ? = '')",
            userId, status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT d.public_id, d.contract_no, p.product_name, d.principal, "
            "       d.annual_rate_snapshot, d.term_months_snapshot, "
            "       DATE_FORMAT(d.start_date, '%Y-%m-%d') AS start_date, "
            "       DATE_FORMAT(d.maturity_date, '%Y-%m-%d') AS maturity_date, "
            "       d.status, a.account_no, "
            "       ROUND(d.principal * d.annual_rate_snapshot "
            "             * DATEDIFF(d.maturity_date, d.start_date) / 365, 2) AS expected_interest, "
            "       DATE_FORMAT(d.created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM deposit_contract d "
            "JOIN deposit_product p ON p.product_id = d.product_id "
            "JOIN bank_account a ON a.account_id = d.account_id "
            "WHERE d.user_id = ? AND (d.status = ? OR ? = '') "
            "ORDER BY d.contract_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["contract_no"] = row["contract_no"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["principal"] = row["principal"].as<std::string>();
            item["annual_rate"] = row["annual_rate_snapshot"].as<std::string>();
            item["term_months"] = row["term_months_snapshot"].as<int>();
            item["start_date"] = row["start_date"].as<std::string>();
            item["maturity_date"] = row["maturity_date"].as<std::string>();
            item["expected_interest"] = row["expected_interest"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["account_no_masked"] = mask::cardNo(row["account_no"].as<std::string>());
            item["created_at"] = row["created_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "deposit list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 提前支取 / 到期支取（幂等；交易密码在控制器入口后校验）
// =====================================================================
drogon::Task<HttpResponsePtr> earlyWithdraw(const drogon::HttpRequestPtr& req,
                                            const std::string& publicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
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
    canon["contract_id"] = publicId;
    canon["mode"] = "early";
    canon["trade_password"] = tradePwd;
    const std::string digest = digestOf(canon);
    co_return co_await db::runFundOp(userId, "/api/v1/deposits/early-withdraw", idemKey, digest,
                                     "deposit-early",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            co_await db::checkTradePwd(tr, userId, tradePwd);
            co_return co_await settleBody(req, tr, userId, publicId, true);
        });
}

drogon::Task<HttpResponsePtr> withdraw(const drogon::HttpRequestPtr& req,
                                       const std::string& publicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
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
    canon["contract_id"] = publicId;
    canon["mode"] = "maturity";
    canon["trade_password"] = tradePwd;
    const std::string digest = digestOf(canon);
    co_return co_await db::runFundOp(userId, "/api/v1/deposits/withdraw", idemKey, digest,
                                     "deposit-withdraw",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            co_await db::checkTradePwd(tr, userId, tradePwd);
            co_return co_await settleBody(req, tr, userId, publicId, false);
        });
}

// =====================================================================
// 合同利息记录（本人；含批量/手工两条路径写入的 interest_record）
// =====================================================================
drogon::Task<HttpResponsePtr> interestRecords(const drogon::HttpRequestPtr& req,
                                              const std::string& publicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT contract_id FROM deposit_contract WHERE public_id = ? AND user_id = ?",
            publicId, userId);
        if (c.empty())
            co_return failAuto(err::kForbidden, "存款合同不存在或不属于本人");
        auto rows = co_await db->execSqlCoro(
            "SELECT interest_type, DATE_FORMAT(period_start, '%Y-%m-%d') AS period_start, "
            "       DATE_FORMAT(period_end, '%Y-%m-%d') AS period_end, rate, days, "
            "       interest_amount, status, "
            "       DATE_FORMAT(posted_at, '%Y-%m-%d %H:%i:%s') AS posted_at "
            "FROM interest_record WHERE contract_id = ? ORDER BY record_id",
            c[0]["contract_id"].as<int64_t>());
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["interest_type"] = row["interest_type"].as<std::string>();
            item["period_start"] = row["period_start"].as<std::string>();
            item["period_end"] = row["period_end"].as<std::string>();
            item["rate"] = row["rate"].as<std::string>();
            item["days"] = row["days"].as<int>();
            item["interest_amount"] = row["interest_amount"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["posted_at"] = row["posted_at"].isNull()
                                    ? Json::Value() : Json::Value(row["posted_at"].as<std::string>());
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "deposit interest db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理端：产品 CRUD（调息只影响新合同；停用不可新购；不物理删除）
// =====================================================================
drogon::Task<HttpResponsePtr> adminProducts(const drogon::HttpRequestPtr& req)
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
            "SELECT COUNT(*) AS n FROM deposit_product WHERE (status = ? OR ? = '')",
            status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, product_name, term_months, annual_rate, min_amount, "
            "       currency_code, status, "
            "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM deposit_product WHERE (status = ? OR ? = '') "
            "ORDER BY product_id LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["term_months"] = row["term_months"].as<int>();
            item["annual_rate"] = row["annual_rate"].as<std::string>();
            item["min_amount"] = row["min_amount"].as<std::string>();
            item["currency_code"] = row["currency_code"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["created_at"] = row["created_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin deposit product db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> createProduct(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, rate, minAmount;
    int termMonths = 0;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::requireString(body, "product_name", 1, 64, "产品名称");
        if (!body["term_months"].isInt())
            co_return failAuto(err::kBadRequest, "存期（月）须为整数");
        termMonths = body["term_months"].asInt();
        bool termOk = false;
        for (int t : {3, 6, 12, 24, 36})
            if (t == termMonths) termOk = true;
        if (!termOk)
            co_return failAuto(err::kBadRequest, "存期须为 3/6/12/24/36 个月");
        rate = validate::requireString(body, "annual_rate", 1, 12, "年利率");
        minAmount = validate::optionalString(body, "min_amount", 20, "起存金额");
        if (!decimal::isValid(rate, 3, 6) || decimal::isZero(rate))
            co_return failAuto(err::kBadRequest, "年利率须为大于 0 的数字（最多 6 位小数），如 0.015000");
        if (!minAmount.empty() && !decimal::isPositiveAmount(minAmount))
            co_return failAuto(err::kAmountInvalid, "起存金额须为大于 0 的数字");
        if (minAmount.empty()) minAmount = "1000";
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto dup = co_await tr->execSqlCoro(
            "SELECT product_id FROM deposit_product WHERE product_name = ?", name);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "同名产品已存在");
        }
        const std::string publicId = crypto::uuidV4();
        co_await tr->execSqlCoro(
            "INSERT INTO deposit_product(public_id, product_name, term_months, annual_rate, "
            "min_amount, currency_code, status) VALUES(?, ?, ?, ?, ?, 'CNY', 'ACTIVE')",
            publicId, name, termMonths, rate, minAmount);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "DEPOSIT_PRODUCT_CREATE";
        e.objectType = "DEPOSIT_PRODUCT";
        e.objectId = publicId;
        e.afterValue = name + " " + std::to_string(termMonths) + "月 @" + rate;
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
        LOG_ERROR << "deposit product create db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateProduct(const drogon::HttpRequestPtr& req,
                                            const std::string& publicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, rate, minAmount, status;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::optionalString(body, "product_name", 64, "产品名称");
        rate = validate::optionalString(body, "annual_rate", 12, "年利率");
        minAmount = validate::optionalString(body, "min_amount", 20, "起存金额");
        if (body.isMember("status") && !body["status"].isNull())
            status = validate::requireEnum(body, "status", {"ACTIVE", "DISABLED"}, "状态");
        if (!rate.empty() && (!decimal::isValid(rate, 3, 6) || decimal::isZero(rate)))
            co_return failAuto(err::kBadRequest, "年利率须为大于 0 的数字（最多 6 位小数）");
        if (!minAmount.empty() && !decimal::isPositiveAmount(minAmount))
            co_return failAuto(err::kAmountInvalid, "起存金额须为大于 0 的数字");
        if (name.empty() && rate.empty() && minAmount.empty() && status.empty())
            co_return failAuto(err::kBadRequest, "至少提供一项要修改的内容");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT product_id, product_name, annual_rate, min_amount, status "
            "FROM deposit_product WHERE public_id = ? FOR UPDATE",
            publicId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "产品不存在");
        }
        const std::string oldName = r[0]["product_name"].as<std::string>();
        if (!name.empty() && name != oldName) {
            auto dup = co_await tr->execSqlCoro(
                "SELECT product_id FROM deposit_product WHERE product_name = ? AND public_id <> ?",
                name, publicId);
            if (!dup.empty()) {
                tr->rollback();
                co_return failAuto(err::kConflict, "同名产品已存在");
            }
        }
        const std::string before = oldName + " @" + r[0]["annual_rate"].as<std::string>() +
                                   " " + r[0]["status"].as<std::string>();
        co_await tr->execSqlCoro(
            "UPDATE deposit_product SET "
            "product_name = CASE WHEN ? = '' THEN product_name ELSE ? END, "
            "annual_rate = CASE WHEN ? = '' THEN annual_rate ELSE CAST(? AS DECIMAL(9,6)) END, "
            "min_amount = CASE WHEN ? = '' THEN min_amount ELSE CAST(? AS DECIMAL(18,2)) END, "
            "status = CASE WHEN ? = '' THEN status ELSE ? END "
            "WHERE public_id = ?",
            name, name, rate, rate, minAmount, minAmount, status, status, publicId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "DEPOSIT_PRODUCT_UPDATE";
        e.objectType = "DEPOSIT_PRODUCT";
        e.objectId = publicId;
        e.beforeValue = before;
        e.afterValue = (name.empty() ? oldName : name) + " @" +
                       (rate.empty() ? r[0]["annual_rate"].as<std::string>() : rate) + " " +
                       (status.empty() ? r[0]["status"].as<std::string>() : status) +
                       "（调息只影响新合同 BR-DEP-06）";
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
        LOG_ERROR << "deposit product update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::deposit