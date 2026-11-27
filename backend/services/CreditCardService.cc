#include "services/CreditCardService.h"

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Decimal.h"
#include "common/Mask.h"
#include "common/Numbers.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AccountService.h"
#include "services/AuditService.h"
#include "services/AuthService.h"

namespace bank::credit {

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

}  // namespace

// =====================================================================
// 审核通过建卡（B5 框架 CREDIT_CARD 分支复用；调用方事务内）
// 额度 = approved_limit（5000–50000 CHECK）；bill_day=5 / due_day=25（BR-CARD-01/03）
// M3：同用户仅一张 ACTIVE 卡由 uk_user_active 生成列唯一键保证
// =====================================================================
drogon::Task<std::string> createCardForApplication(
    const std::shared_ptr<Transaction>& tr,
    int64_t applicationId, int64_t operatorId)
{
    auto app = co_await tr->execSqlCoro(
        "SELECT application_id, user_id, card_product_id, approved_limit, status "
        "FROM credit_card_application WHERE application_id = ? FOR UPDATE",
        applicationId);
    if (app.empty() || app[0]["status"].as<std::string>() != "PENDING")
        throw std::runtime_error("信用卡申请状态已变化");
    if (app[0]["approved_limit"].isNull())
        throw std::runtime_error("审批额度未确定，无法通过");
    const int64_t userId = app[0]["user_id"].as<int64_t>();
    // M3 复查（DB 唯一键兜底）：同用户已有 ACTIVE 卡 → 拒绝
    auto act = co_await tr->execSqlCoro(
        "SELECT card_id FROM credit_card WHERE user_id = ? AND status = 'ACTIVE'", userId);
    if (!act.empty())
        throw std::runtime_error("该用户已持有正常状态信用卡");

    const std::string cardNo = co_await numbers::cardNo(tr);
    const std::string cardPublic = crypto::uuidV4();
    co_await tr->execSqlCoro(
        "INSERT INTO credit_card(public_id, card_no, user_id, application_id, card_product_id, "
        "total_limit, used_limit, bill_day, due_day, status, issued_at) "
        "VALUES(?, ?, ?, ?, ?, ?, 0, 5, 25, 'ACTIVE', NOW(3))",
        cardPublic, cardNo, userId, applicationId,
        app[0]["card_product_id"].as<int64_t>(),
        app[0]["approved_limit"].as<std::string>());
    co_await tr->execSqlCoro(
        "UPDATE credit_card_application SET status = 'APPROVED', reviewed_by = ?, "
        "reviewed_at = NOW(3) WHERE application_id = ?",
        operatorId, applicationId);
    co_return cardPublic;
}

// =====================================================================
// 卡产品列表（用户侧 ACTIVE）
// =====================================================================
drogon::Task<HttpResponsePtr> listCardProducts(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, product_name, card_level, credit_limit_min, credit_limit_max, "
            "       annual_fee_rule FROM card_product WHERE status = 'ACTIVE' ORDER BY product_id");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["card_level"] = row["card_level"].as<std::string>();
            item["credit_limit_min"] = row["credit_limit_min"].as<std::string>();
            item["credit_limit_max"] = row["credit_limit_max"].as<std::string>();
            item["annual_fee_rule"] = row["annual_fee_rule"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "card product list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 信用卡申请（同用户最多一张正常或待审核 BR-CARD-01；D1 pending_marker 唯一键兜底）
// =====================================================================
drogon::Task<HttpResponsePtr> apply(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string productId, occupation, annualIncome;
    try {
        const auto& body = validate::jsonObject(req);
        productId = validate::requireString(body, "card_product_id", 36, 36, "卡产品");
        occupation = validate::requireString(body, "occupation", 1, 32, "职业");
        annualIncome = validate::requireString(body, "annual_income", 1, 20, "年收入");
        if (!decimal::isValid(annualIncome, 16, 2))
            co_return failAuto(err::kAmountInvalid, "年收入须为非负数字，最多两位小数");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto pr = co_await tr->execSqlCoro(
            "SELECT product_id, product_name, status FROM card_product WHERE public_id = ?",
            productId);
        if (pr.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "卡产品不存在");
        }
        if (pr[0]["status"].as<std::string>() != "ACTIVE") {
            tr->rollback();
            co_return failAuto(err::kStatusInvalid, "卡产品已停用，不可申请");
        }
        auto act = co_await tr->execSqlCoro(
            "SELECT card_id FROM credit_card WHERE user_id = ? AND status = 'ACTIVE'", userId);
        if (!act.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "您已持有正常状态信用卡（每人限一张）");
        }
        auto pend = co_await tr->execSqlCoro(
            "SELECT application_id FROM credit_card_application "
            "WHERE user_id = ? AND status = 'PENDING'",
            userId);
        if (!pend.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "已有待审核的信用卡申请");
        }
        const std::string appNo = co_await numbers::bizNo(tr, "APP", "seq_app", 8);
        const std::string appPublic = crypto::uuidV4();
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO credit_card_application(public_id, application_no, user_id, "
            "card_product_id, occupation, annual_income, status, applied_at) "
            "VALUES(?, ?, ?, ?, ?, ?, 'PENDING', NOW(3))",
            appPublic, appNo, userId, pr[0]["product_id"].as<int64_t>(),
            occupation, annualIncome);
        const int64_t appId = static_cast<int64_t>(ins.insertId());
        Json::Value detail;
        detail["card_product"] = pr[0]["product_name"].as<std::string>();
        detail["occupation"] = occupation;
        detail["annual_income"] = annualIncome;
        Json::StreamWriterBuilder wb;
        wb["indentation"] = "";
        wb["emitUTF8"] = true;
        co_await account::insertApproval(tr, "CREDIT_CARD", appId,
                                         Json::writeString(wb, detail), userId);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "CREDIT_CARD_APPLY";
        e.objectType = "CREDIT_CARD_APPLICATION";
        e.objectId = appPublic;
        e.afterValue = pr[0]["product_name"].as<std::string>();
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["public_id"] = appPublic;
        data["application_no"] = appNo;
        data["status"] = "PENDING";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "credit apply db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 本人信用卡概览（脱敏；可用额度 SQL 计算；含申请记录状态）
// =====================================================================
drogon::Task<HttpResponsePtr> myCards(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT c.public_id, c.card_no, p.product_name, p.card_level, c.total_limit, "
            "       c.used_limit, c.total_limit - c.used_limit AS available_limit, "
            "       c.bill_day, c.due_day, c.status, "
            "       DATE_FORMAT(c.issued_at, '%Y-%m-%d %H:%i:%s') AS issued_at "
            "FROM credit_card c JOIN card_product p ON p.product_id = c.card_product_id "
            "WHERE c.user_id = ? ORDER BY c.card_id DESC",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["card_no"] = mask::cardNo(row["card_no"].as<std::string>());
            item["product_name"] = row["product_name"].as<std::string>();
            item["card_level"] = row["card_level"].as<std::string>();
            item["total_limit"] = row["total_limit"].as<std::string>();
            item["used_limit"] = row["used_limit"].as<std::string>();
            item["available_limit"] = row["available_limit"].as<std::string>();
            item["bill_day"] = row["bill_day"].as<int>();
            item["due_day"] = row["due_day"].as<int>();
            item["status"] = row["status"].as<std::string>();
            item["issued_at"] = row["issued_at"].as<std::string>();
            list.append(item);
        }
        auto apps = co_await db->execSqlCoro(
            "SELECT a.public_id, a.application_no, p.product_name, a.status, a.approved_limit, "
            "       a.reject_reason, DATE_FORMAT(a.applied_at, '%Y-%m-%d %H:%i:%s') AS applied_at "
            "FROM credit_card_application a "
            "JOIN card_product p ON p.product_id = a.card_product_id "
            "WHERE a.user_id = ? ORDER BY a.application_id DESC LIMIT 20",
            userId);
        Json::Value appList(Json::arrayValue);
        for (const auto& row : apps) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["application_no"] = row["application_no"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["approved_limit"] = row["approved_limit"].isNull()
                                         ? Json::Value() : Json::Value(row["approved_limit"].as<std::string>());
            item["reject_reason"] = row["reject_reason"].isNull()
                                        ? "" : row["reject_reason"].as<std::string>();
            item["applied_at"] = row["applied_at"].as<std::string>();
            appList.append(item);
        }
        Json::Value data;
        data["cards"] = list;
        data["applications"] = appList;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "my credit cards db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 账单查询（本人卡；status/card 筛选；分页）
// =====================================================================
drogon::Task<HttpResponsePtr> bills(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string status, cardId;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status",
                                     {"UNPAID", "PARTIALLY_PAID", "PAID", "OVERDUE"}, "状态筛选");
        cardId = req->getParameter("card_id");
        if (!cardId.empty() && cardId.size() != 36)
            co_return failAuto(err::kBadRequest, "卡标识须为 UUID");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM credit_card_bill b "
            "JOIN credit_card c ON c.card_id = b.card_id "
            "WHERE c.user_id = ? AND (b.status = ? OR ? = '') "
            "AND (c.public_id = ? OR ? = '')",
            userId, status, status, cardId, cardId);
        auto rows = co_await db->execSqlCoro(
            "SELECT b.public_id, b.bill_no, b.bill_period, c.public_id AS card_public_id, "
            "       c.card_no, DATE_FORMAT(b.period_start, '%Y-%m-%d') AS period_start, "
            "       DATE_FORMAT(b.period_end, '%Y-%m-%d') AS period_end, "
            "       b.bill_amount, b.paid_amount, b.unpaid_amount, "
            "       DATE_FORMAT(b.due_date, '%Y-%m-%d') AS due_date, b.status, "
            "       DATE_FORMAT(b.generated_at, '%Y-%m-%d %H:%i:%s') AS generated_at "
            "FROM credit_card_bill b JOIN credit_card c ON c.card_id = b.card_id "
            "WHERE c.user_id = ? AND (b.status = ? OR ? = '') "
            "AND (c.public_id = ? OR ? = '') "
            "ORDER BY b.bill_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, status, status, cardId, cardId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["bill_no"] = row["bill_no"].as<std::string>();
            item["bill_period"] = row["bill_period"].as<std::string>();
            item["card_public_id"] = row["card_public_id"].as<std::string>();
            item["card_no_masked"] = mask::cardNo(row["card_no"].as<std::string>());
            item["period_start"] = row["period_start"].as<std::string>();
            item["period_end"] = row["period_end"].as<std::string>();
            item["bill_amount"] = row["bill_amount"].as<std::string>();
            item["paid_amount"] = row["paid_amount"].as<std::string>();
            item["unpaid_amount"] = row["unpaid_amount"].as<std::string>();
            item["due_date"] = row["due_date"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["generated_at"] = row["generated_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "credit bills db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 账单明细（归属校验；商户名快照 BR-TXN-06）
// =====================================================================
drogon::Task<HttpResponsePtr> billItems(const drogon::HttpRequestPtr& req,
                                        const std::string& billPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    try {
        pg = Paging::fromRequest(req);
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto b = co_await db->execSqlCoro(
            "SELECT b.bill_id, b.bill_no FROM credit_card_bill b "
            "JOIN credit_card c ON c.card_id = b.card_id "
            "WHERE b.public_id = ? AND c.user_id = ?",
            billPublicId, userId);
        if (b.empty())
            co_return failAuto(err::kForbidden, "账单不存在或不属于本人");
        const int64_t billId = b[0]["bill_id"].as<int64_t>();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM bill_item WHERE bill_id = ?", billId);
        auto rows = co_await db->execSqlCoro(
            "SELECT i.merchant_name_snapshot, i.amount, "
            "       DATE_FORMAT(i.posted_at, '%Y-%m-%d %H:%i:%s') AS posted_at, "
            "       t.txn_no "
            "FROM bill_item i JOIN `transaction` t ON t.txn_id = i.txn_id "
            "WHERE i.bill_id = ? ORDER BY i.item_id LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            billId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["merchant_name"] = row["merchant_name_snapshot"].as<std::string>();
            item["amount"] = row["amount"].as<std::string>();
            item["posted_at"] = row["posted_at"].as<std::string>();
            item["txn_no"] = row["txn_no"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "bill items db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 还款（部分/全额 BR-CARD-04；≤未还金额；扣借记账户 + DEBIT 流水；
// 账单 paid/unpaid 更新 + 卡额度恢复；冻结卡允许还款 BR-TXN-02）
// =====================================================================
drogon::Task<HttpResponsePtr> repay(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const std::string idemKey = req->getHeader("Idempotency-Key");

    std::string billId, accountId, amount, tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        billId = validate::requireString(body, "bill_id", 36, 36, "账单");
        accountId = validate::requireString(body, "account_id", 36, 36, "扣款账户");
        amount = validate::requireString(body, "amount", 1, 20, "还款金额");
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
    canon["bill_id"] = billId;
    canon["account_id"] = accountId;
    canon["amount"] = amount;
    canon["trade_password"] = tradePwd;
    const std::string digest = digestOf(canon);

    co_return co_await db::runFundOp(userId, "/api/v1/credit-card-payments", idemKey, digest,
                                     "credit-repay",
        [&](const std::shared_ptr<Transaction>& tr) -> drogon::Task<Json::Value> {
            // 账单归属 + 行锁
            auto br = co_await tr->execSqlCoro(
                "SELECT b.bill_id, b.bill_no, b.card_id, b.bill_amount, b.paid_amount, "
                "       b.unpaid_amount, b.status "
                "FROM credit_card_bill b JOIN credit_card c ON c.card_id = b.card_id "
                "WHERE b.public_id = ? AND c.user_id = ? FOR UPDATE",
                billId, userId);
            if (br.empty())
                throw db::BizFail{err::kForbidden, "账单不存在或不属于本人"};
            const auto b = br[0];
            if (b["status"].as<std::string>() == "PAID")
                throw db::BizFail{err::kStatusInvalid, "该账单已还清"};
            const int64_t billIdInternal = b["bill_id"].as<int64_t>();
            const int64_t cardId = b["card_id"].as<int64_t>();

            auto le = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) <= unpaid_amount) AS ok "
                "FROM credit_card_bill WHERE bill_id = ?",
                amount, billIdInternal);
            if (le[0]["ok"].as<int>() == 0)
                throw db::BizFail{err::kAmountInvalid,
                                  "还款金额不得超过未还金额 " +
                                      b["unpaid_amount"].as<std::string>() + " 元"};

            // 卡行锁（额度恢复；CLOSED 卡拒绝还款入账口径：销户前须还清账单）
            auto cr = co_await tr->execSqlCoro(
                "SELECT status, card_no FROM credit_card WHERE card_id = ? FOR UPDATE", cardId);
            if (cr[0]["status"].as<std::string>() == "CLOSED")
                throw db::BizFail{err::kStatusInvalid, "信用卡已销户"};

            // 借记账户：归属 + 锁 + ACTIVE + 余额（冻结/挂失账户禁止转出，B5 口径）
            auto ar = co_await tr->execSqlCoro(
                "SELECT account_id, currency_code FROM bank_account "
                "WHERE public_id = ? AND user_id = ?",
                accountId, userId);
            if (ar.empty())
                throw db::BizFail{err::kForbidden, "扣款账户不存在或不属于本人"};
            if (ar[0]["currency_code"].as<std::string>() != "CNY")
                throw db::BizFail{err::kBadRequest, "信用卡还款仅支持人民币账户"};
            const int64_t accId = ar[0]["account_id"].as<int64_t>();
            const auto locks = co_await db::lockAccountsForUpdate(tr, {accId});
            if (locks.empty())
                throw db::BizFail{err::kStatusInvalid, "账户状态已变化，请刷新后重试"};
            if (locks[0]["status"].as<std::string>() != "ACTIVE")
                throw db::BizFail{err::kStatusInvalid, "扣款账户非正常状态，无法还款"};
            co_await db::checkTradePwd(tr, userId, tradePwd);
            auto bal = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) <= balance - frozen_amount) AS ok "
                "FROM bank_account WHERE account_id = ?",
                amount, accId);
            if (bal[0]["ok"].as<int>() == 0)
                throw db::BizFail{err::kBalanceInsufficient, "可用余额不足"};

            const std::string txnNo = co_await numbers::bizNo(tr, "TXN", "seq_txn", 10);
            const std::string txnPublic = crypto::uuidV4();
            const std::string maskedCard = mask::cardNo(cr[0]["card_no"].as<std::string>());
            co_await tr->execSqlCoro(
                "INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, "
                "currency_code, card_id, status, biz_order_no, counterparty_snapshot, remark, txn_time) "
                "VALUES(?, ?, ?, 'CARD_REPAY', ?, 'CNY', ?, 'SUCCESS', ?, ?, '信用卡还款', NOW(3))",
                txnPublic, txnNo, userId, amount, cardId,
                b["bill_no"].as<std::string>(), maskedCard);
            const auto tid = co_await tr->execSqlCoro(
                "SELECT txn_id, DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS t "
                "FROM `transaction` WHERE public_id = ?",
                txnPublic);
            const int64_t txnId = tid[0]["txn_id"].as<int64_t>();

            if (!co_await db::debitAccount(tr, accId, amount))
                throw db::BizFail{err::kBalanceInsufficient, "可用余额不足（并发变动）"};
            const std::string balAfter = co_await db::balanceOf(tr, accId);
            co_await db::insertFlow(tr, accId, txnId, "DEBIT", amount, "CNY", balAfter);

            co_await tr->execSqlCoro(
                "INSERT INTO repayment(card_id, bill_id, account_id, amount, txn_id, status, repaid_at) "
                "VALUES(?, ?, ?, ?, ?, 'SUCCESS', NOW(3))",
                cardId, billIdInternal, accId, amount, txnId);

            // 账单：paid+=amount, unpaid-=amount, 状态迁移（守卫 unpaid>=amount）
            auto ub = co_await tr->execSqlCoro(
                "UPDATE credit_card_bill SET paid_amount = paid_amount + CAST(? AS DECIMAL(18,2)), "
                "unpaid_amount = unpaid_amount - CAST(? AS DECIMAL(18,2)), "
                "status = CASE WHEN unpaid_amount - CAST(? AS DECIMAL(18,2)) <= 0 THEN 'PAID' "
                "         ELSE 'PARTIALLY_PAID' END "
                "WHERE bill_id = ? AND unpaid_amount >= CAST(? AS DECIMAL(18,2))",
                amount, amount, amount, billIdInternal, amount);
            if (ub.affectedRows() != 1)
                throw db::BizFail{err::kConflict, "账单状态已变化（并发还款），请刷新后重试"};

            // 额度恢复（守卫 used>=amount；正常恒成立，防御冲正等异常态）
            auto uc = co_await tr->execSqlCoro(
                "UPDATE credit_card SET used_limit = GREATEST(0, used_limit - CAST(? AS DECIMAL(18,2))) "
                "WHERE card_id = ?",
                amount, cardId);
            if (uc.affectedRows() != 1)
                throw db::BizFail{err::kInternalError, "额度恢复失败"};

            auto after = co_await tr->execSqlCoro(
                "SELECT b.unpaid_amount, b.status, c.total_limit - c.used_limit AS available "
                "FROM credit_card_bill b JOIN credit_card c ON c.card_id = b.card_id "
                "WHERE b.bill_id = ?",
                billIdInternal);

            audit::Entry e;
            e.operatorId = userId;
            e.operatorRole = "USER";
            e.actionType = "CARD_REPAY";
            e.objectType = "CREDIT_CARD_BILL";
            e.objectId = billId;
            e.afterValue = amount + " CNY -> " + maskedCard;
            e.requestId = requestId;
            e.ipAddress = auth::clientIp(req);
            e.result = "SUCCESS";
            co_await audit::write(tr, e);

            Json::Value data;
            data["txn_no"] = txnNo;
            data["bill_id"] = billId;
            data["amount"] = amount;
            data["bill_status"] = after[0]["status"].as<std::string>();
            data["unpaid_amount"] = after[0]["unpaid_amount"].as<std::string>();
            data["available_limit"] = after[0]["available"].as<std::string>();
            data["balance_after"] = balAfter;
            data["txn_time"] = tid[0]["t"].as<std::string>();
            co_return data;
        });
}

// =====================================================================
// 信用卡交易记录（CARD_PAY / CARD_REPAY；分页 + 类型筛选）
// =====================================================================
drogon::Task<HttpResponsePtr> cardTransactions(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string txnType;
    try {
        pg = Paging::fromRequest(req);
        txnType = validate::queryEnum(req, "txn_type", {"CARD_PAY", "CARD_REPAY"}, "类型筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM `transaction` "
            "WHERE user_id = ? AND txn_type IN ('CARD_PAY', 'CARD_REPAY') "
            "AND (txn_type = ? OR ? = '')",
            userId, txnType, txnType);
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, txn_no, txn_type, amount, status, counterparty_snapshot, "
            "       biz_order_no, remark, "
            "       DATE_FORMAT(txn_time, '%Y-%m-%d %H:%i:%s') AS txn_time "
            "FROM `transaction` "
            "WHERE user_id = ? AND txn_type IN ('CARD_PAY', 'CARD_REPAY') "
            "AND (txn_type = ? OR ? = '') "
            "ORDER BY txn_time DESC, txn_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, txnType, txnType);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["txn_no"] = row["txn_no"].as<std::string>();
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["amount"] = row["amount"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["counterparty_snapshot"] = row["counterparty_snapshot"].isNull()
                                                ? "" : row["counterparty_snapshot"].as<std::string>();
            item["biz_order_no"] = row["biz_order_no"].isNull()
                                       ? "" : row["biz_order_no"].as<std::string>();
            item["remark"] = row["remark"].isNull() ? "" : row["remark"].as<std::string>();
            item["txn_time"] = row["txn_time"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "card transactions db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理端：卡产品 CRUD
// =====================================================================
drogon::Task<HttpResponsePtr> adminCardProducts(const drogon::HttpRequestPtr& req)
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
            "SELECT COUNT(*) AS n FROM card_product WHERE (status = ? OR ? = '')",
            status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, product_name, card_level, credit_limit_min, credit_limit_max, "
            "       annual_fee_rule, status FROM card_product WHERE (status = ? OR ? = '') "
            "ORDER BY product_id LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["product_name"] = row["product_name"].as<std::string>();
            item["card_level"] = row["card_level"].as<std::string>();
            item["credit_limit_min"] = row["credit_limit_min"].as<std::string>();
            item["credit_limit_max"] = row["credit_limit_max"].as<std::string>();
            item["annual_fee_rule"] = row["annual_fee_rule"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin card product db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> createCardProduct(const drogon::HttpRequestPtr& req)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, level, limitMin, limitMax, feeRule;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::requireString(body, "product_name", 1, 64, "产品名称");
        level = validate::requireString(body, "card_level", 1, 16, "卡等级");
        limitMin = validate::requireString(body, "credit_limit_min", 1, 20, "额度下限");
        limitMax = validate::requireString(body, "credit_limit_max", 1, 20, "额度上限");
        feeRule = validate::requireString(body, "annual_fee_rule", 1, 128, "年费规则");
        if (!decimal::isPositiveAmount(limitMin) || !decimal::isPositiveAmount(limitMax))
            co_return failAuto(err::kAmountInvalid, "额度须为大于 0 的数字");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto chk = co_await tr->execSqlCoro(
            "SELECT (CAST(? AS DECIMAL(18,2)) <= CAST(? AS DECIMAL(18,2))) AS ok",
            limitMin, limitMax);
        if (chk[0]["ok"].as<int>() == 0) {
            tr->rollback();
            co_return failAuto(err::kBadRequest, "额度下限不得大于上限");
        }
        auto dup = co_await tr->execSqlCoro(
            "SELECT product_id FROM card_product WHERE product_name = ?", name);
        if (!dup.empty()) {
            tr->rollback();
            co_return failAuto(err::kConflict, "同名卡产品已存在");
        }
        const std::string publicId = crypto::uuidV4();
        co_await tr->execSqlCoro(
            "INSERT INTO card_product(public_id, product_name, card_level, credit_limit_min, "
            "credit_limit_max, annual_fee_rule, status) VALUES(?, ?, ?, ?, ?, ?, 'ACTIVE')",
            publicId, name, level, limitMin, limitMax, feeRule);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "CARD_PRODUCT_CREATE";
        e.objectType = "CARD_PRODUCT";
        e.objectId = publicId;
        e.afterValue = name + " " + limitMin + "–" + limitMax;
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
        LOG_ERROR << "card product create db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateCardProduct(const drogon::HttpRequestPtr& req,
                                                const std::string& publicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string name, feeRule, status;
    try {
        const auto& body = validate::jsonObject(req);
        name = validate::optionalString(body, "product_name", 64, "产品名称");
        feeRule = validate::optionalString(body, "annual_fee_rule", 128, "年费规则");
        if (body.isMember("status") && !body["status"].isNull())
            status = validate::requireEnum(body, "status", {"ACTIVE", "DISABLED"}, "状态");
        if (name.empty() && feeRule.empty() && status.empty())
            co_return failAuto(err::kBadRequest, "至少提供一项要修改的内容");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT product_id, product_name, status FROM card_product "
            "WHERE public_id = ? FOR UPDATE",
            publicId);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "卡产品不存在");
        }
        const std::string oldName = r[0]["product_name"].as<std::string>();
        if (!name.empty() && name != oldName) {
            auto dup = co_await tr->execSqlCoro(
                "SELECT product_id FROM card_product WHERE product_name = ? AND public_id <> ?",
                name, publicId);
            if (!dup.empty()) {
                tr->rollback();
                co_return failAuto(err::kConflict, "同名卡产品已存在");
            }
        }
        const std::string before = oldName + "/" + r[0]["status"].as<std::string>();
        co_await tr->execSqlCoro(
            "UPDATE card_product SET "
            "product_name = CASE WHEN ? = '' THEN product_name ELSE ? END, "
            "annual_fee_rule = CASE WHEN ? = '' THEN annual_fee_rule ELSE ? END, "
            "status = CASE WHEN ? = '' THEN status ELSE ? END "
            "WHERE public_id = ?",
            name, name, feeRule, feeRule, status, status, publicId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "CARD_PRODUCT_UPDATE";
        e.objectType = "CARD_PRODUCT";
        e.objectId = publicId;
        e.beforeValue = before;
        e.afterValue = (name.empty() ? oldName : name) + "/" +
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
        LOG_ERROR << "card product update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::credit