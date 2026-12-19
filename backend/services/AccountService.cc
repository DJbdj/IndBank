#include "services/AccountService.h"

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Mask.h"
#include "common/Numbers.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/AuthService.h"

#include <map>
#include <stdexcept>

namespace bank::account {

using drogon::HttpResponsePtr;
using drogon::orm::Transaction;

namespace {

// 13.1 账户状态机（申请状态不入此机）
const std::map<std::string, std::vector<std::string>>& transitions()
{
    static const std::map<std::string, std::vector<std::string>> m = {
        {"ACTIVE", {"FROZEN", "LOST", "CLOSED"}},
        {"FROZEN", {"ACTIVE"}},
        {"LOST", {"ACTIVE"}},
        {"CLOSED", {}},
    };
    return m;
}

drogon::Task<drogon::orm::Result> ownedAccountRow(
    const std::shared_ptr<Transaction>& tr, int64_t userId, const std::string& publicId)
{
    co_return co_await tr->execSqlCoro(
        "SELECT account_id, public_id, account_no, user_id, currency_code, balance, "
        "       frozen_amount, status, account_alias, default_marker "
        "FROM bank_account WHERE public_id = ? AND user_id = ? FOR UPDATE",
        publicId, userId);
}

std::string attrStr(const drogon::HttpRequestPtr& req, const char* key)
{
    return req->attributes()->get<std::string>(key);
}

}  // namespace

// =====================================================================
// 审核框架公共入口（B5 抽出，CP1 信用卡申请等跨模块复用；调用方事务内）
// =====================================================================
drogon::Task<> insertApproval(
    const std::shared_ptr<Transaction>& tr,
    const std::string& bizType,
    int64_t bizId,
    const std::string& detailJson,
    int64_t applicantId)
{
    const std::string no = co_await numbers::bizNo(tr, "APV", "seq_apv", 8);
    co_await tr->execSqlCoro(
        "INSERT INTO approval_record "
        "(public_id, approval_no, biz_type, biz_id, apply_detail, applicant_id, result, applied_at) "
        "VALUES (?, ?, ?, ?, ?, ?, 'PENDING', NOW(3))",
        crypto::uuidV4(), no, bizType, bizId, detailJson, applicantId);
}

drogon::Task<bool> hasPending(
    const std::shared_ptr<Transaction>& tr, const std::string& bizType, int64_t bizId)
{
    auto r = co_await tr->execSqlCoro(
        "SELECT approval_id FROM approval_record "
        "WHERE biz_type = ? AND biz_id = ? AND result = 'PENDING'",
        bizType, bizId);
    co_return !r.empty();
}

// =====================================================================
// 状态迁移 + 触发器留痕回填
// =====================================================================
drogon::Task<> changeStatus(
    const std::shared_ptr<Transaction>& tr,
    int64_t accountId,
    const std::string& from,
    const std::string& to,
    const std::string& reason,
    int64_t approvalId,
    int64_t operatorId,
    bool alsoCard)
{
    const auto& m = transitions();
    auto it = m.find(from);
    bool allowed = false;
    if (it != m.end())
        for (const auto& t : it->second)
            if (t == to) allowed = true;
    if (!allowed)
        throw std::runtime_error("非法状态迁移：" + from + " → " + to);

    auto r = co_await tr->execSqlCoro(
        "UPDATE bank_account SET status = ? WHERE account_id = ? AND status = ?",
        to, accountId, from);
    if (r.affectedRows() == 0)
        throw std::runtime_error("账户状态已变化，请刷新后重试");
    if (alsoCard)
        co_await tr->execSqlCoro(
            "UPDATE bank_card SET status = ? WHERE account_id = ? AND status = ?",
            to, accountId, from);
    // 触发器已写留痕行；同事务回填业务原因/审核/操作者
    co_await tr->execSqlCoro(
        "UPDATE account_status_log SET reason = ?, approval_id = ?, operator_id = ? "
        "WHERE account_id = ? AND old_status = ? AND new_status = ? "
        "ORDER BY log_id DESC LIMIT 1",
        reason,
        approvalId == 0 ? std::optional<int64_t>{} : std::optional<int64_t>{approvalId},
        operatorId == 0 ? std::optional<int64_t>{} : std::optional<int64_t>{operatorId},
        accountId, from, to);
    co_return;
}

// =====================================================================
// 销户条件（BR-ACC-04）
// =====================================================================
drogon::Task<std::string> closeBlockReason(
    const std::shared_ptr<Transaction>& tr, int64_t accountId)
{
    auto a = co_await tr->execSqlCoro(
        "SELECT user_id, status, (balance <> 0 OR frozen_amount <> 0) AS money_left "
        "FROM bank_account WHERE account_id = ?",
        accountId);
    if (a.empty()) co_return "账户不存在";
    if (a[0]["status"].as<std::string>() != "ACTIVE")
        co_return "仅正常状态账户可申请销户（挂失/冻结须先恢复）";
    if (a[0]["money_left"].as<bool>())
        co_return "余额或冻结金额不为零，请先支取/转出";
    const int64_t userId = a[0]["user_id"].as<int64_t>();
    auto dep = co_await tr->execSqlCoro(
        "SELECT COUNT(*) AS n FROM deposit_contract "
        "WHERE account_id = ? AND status IN ('ACTIVE','MATURED')",
        accountId);
    if (dep[0]["n"].as<int64_t>() > 0) co_return "存在未结清定期存款，请先支取或等待到期";
    auto wm = co_await tr->execSqlCoro(
        "SELECT COUNT(*) AS n FROM wealth_position WHERE user_id = ? AND status = 'HOLDING'",
        userId);
    if (wm[0]["n"].as<int64_t>() > 0) co_return "存在理财持仓，请先赎回";
    auto fd = co_await tr->execSqlCoro(
        "SELECT COUNT(*) AS n FROM fund_position WHERE user_id = ? AND status = 'HOLDING'",
        userId);
    if (fd[0]["n"].as<int64_t>() > 0) co_return "存在基金持仓，请先赎回";
    auto bill = co_await tr->execSqlCoro(
        "SELECT COUNT(*) AS n FROM credit_card_bill b "
        "JOIN credit_card c ON c.card_id = b.card_id "
        "WHERE c.user_id = ? AND b.unpaid_amount > 0",
        userId);
    if (bill[0]["n"].as<int64_t>() > 0) co_return "存在未还清信用卡账单";
    auto txn = co_await tr->execSqlCoro(
        "SELECT COUNT(*) AS n FROM transaction WHERE user_id = ? AND status = 'PENDING'",
        userId);
    if (txn[0]["n"].as<int64_t>() > 0) co_return "存在待处理交易";
    // 排除 CLOSE_ACCOUNT 自身：审核通过时该审核仍 PENDING（uk_biz 保证仅一条），
    // 重复销户申请由 applyClose 的 hasPending 单独拦截
    auto ap = co_await tr->execSqlCoro(
        "SELECT COUNT(*) AS n FROM approval_record "
        "WHERE biz_id = ? AND result = 'PENDING' AND biz_type <> 'CLOSE_ACCOUNT'",
        accountId);
    if (ap[0]["n"].as<int64_t>() > 0) co_return "存在待处理申请/审核";
    co_return "";
}

// =====================================================================
// 开户审核通过：建户 + 建卡 + 限额默认行
// =====================================================================
drogon::Task<int64_t> createAccountWithCard(
    const std::shared_ptr<Transaction>& tr,
    int64_t userId,
    const std::string& currencyCode)
{
    const std::string accNo = co_await numbers::accountNo(tr);
    const std::string cardNo = co_await numbers::cardNo(tr);
    // 首账户默认标记=1，其余 NULL（D1 NULL 技巧）
    auto cnt = co_await tr->execSqlCoro(
        "SELECT COUNT(*) AS n FROM bank_account WHERE user_id = ?", userId);
    const bool first = cnt[0]["n"].as<int64_t>() == 0;
    auto ins = co_await tr->execSqlCoro(
        "INSERT INTO bank_account "
        "(public_id, account_no, user_id, currency_code, balance, frozen_amount, status, "
        "         default_marker, opened_at) "
        "VALUES (?, ?, ?, ?, 0, 0, 'ACTIVE', ?, NOW(3))",
        crypto::uuidV4(), accNo, userId, currencyCode,
        first ? std::optional<int64_t>{1} : std::optional<int64_t>{});
    const int64_t accountId = static_cast<int64_t>(ins.insertId());
    co_await tr->execSqlCoro(
        "INSERT INTO bank_card (public_id, card_no, account_id, status, issued_at) "
        "VALUES (?, ?, ?, 'ACTIVE', NOW(3))",
        crypto::uuidV4(), cardNo, accountId);
    // 限额默认行（user_limit 为用户级：仅首户创建；再开户 IGNORE 避唯一键冲突）
    co_await tr->execSqlCoro(
        "INSERT IGNORE INTO user_limit "
        "(user_id, txn_type, per_txn_limit, daily_limit, used_amount, used_date) "
        "SELECT ?, txn_type, per_txn_default, daily_default, 0, CURDATE() FROM limit_config "
        "WHERE is_enabled = 1",
        userId);
    co_return accountId;
}

// =====================================================================
// 用户侧接口
// =====================================================================
drogon::Task<HttpResponsePtr> applyOpen(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string ccy;
    try {
        const auto& body = validate::jsonObject(req);
        ccy = validate::requireString(body, "currency_code", 3, 3, "币种");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto cur = co_await tr->execSqlCoro(
            "SELECT currency_code FROM currency WHERE currency_code = ?", ccy);
        if (cur.empty())
            co_return failAuto(err::kBadRequest, "币种不存在");
        // M2 跨表不变量复查：同用户同币种已有 ACTIVE 账户 → 拒绝
        auto act = co_await tr->execSqlCoro(
            "SELECT account_id FROM bank_account "
            "WHERE user_id = ? AND currency_code = ? AND status = 'ACTIVE'",
            userId, ccy);
        if (!act.empty())
            co_return failAuto(err::kConflict, "该币种已有正常账户");
        auto pend = co_await tr->execSqlCoro(
            "SELECT application_id FROM account_application "
            "WHERE user_id = ? AND currency_code = ? AND status = 'PENDING'",
            userId, ccy);
        if (!pend.empty())
            co_return failAuto(err::kConflict, "该币种已有待审核开户申请");
        const std::string appNo = co_await numbers::bizNo(tr, "APP", "seq_app", 8);
        const std::string appPublic = crypto::uuidV4();
        auto ins = co_await tr->execSqlCoro(
            "INSERT INTO account_application "
            "(public_id, application_no, user_id, currency_code, status, applied_at) "
            "VALUES (?, ?, ?, ?, 'PENDING', NOW(3))",
            appPublic, appNo, userId, ccy);
        const int64_t appId = static_cast<int64_t>(ins.insertId());
        Json::Value detail;
        detail["currency_code"] = ccy;
        Json::StreamWriterBuilder wb;
        wb["indentation"] = "";
        co_await insertApproval(tr, "ACCOUNT_OPEN", appId, Json::writeString(wb, detail), userId);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "ACCOUNT_APPLY";
        e.objectType = "ACCOUNT_APPLICATION";
        e.objectId = appPublic;
        e.afterValue = ccy;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["public_id"] = appPublic;
        data["application_no"] = appNo;
        data["status"] = "PENDING";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "apply open db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> listApplications(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    Paging pg;
    std::string status;
    try {
        pg = Paging::fromRequest(req);
        status = validate::queryEnum(req, "status",
                                     {"PENDING", "APPROVED", "REJECTED", "CANCELLED"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM account_application "
            "WHERE user_id = ? AND (status = ? OR ? = '')",
            userId, status, status);
        const int64_t total = c[0]["n"].as<int64_t>();
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, application_no, currency_code, status, reject_reason, "
            "       DATE_FORMAT(applied_at, '%Y-%m-%d %H:%i:%s') AS applied_at, "
            "       DATE_FORMAT(reviewed_at, '%Y-%m-%d %H:%i:%s') AS reviewed_at "
            "FROM account_application WHERE user_id = ? AND (status = ? OR ? = '') "
            "ORDER BY applied_at DESC, application_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            userId, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["application_no"] = row["application_no"].as<std::string>();
            item["currency_code"] = row["currency_code"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["reject_reason"] = row["reject_reason"].isNull() ? "" : row["reject_reason"].as<std::string>();
            item["applied_at"] = row["applied_at"].as<std::string>();
            item["reviewed_at"] = row["reviewed_at"].isNull() ? Json::Value() : Json::Value(row["reviewed_at"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, total, pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "list applications db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> detail(const drogon::HttpRequestPtr& req,
                                     const std::string& publicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto r = co_await db->execSqlCoro(
            "SELECT a.public_id, a.account_no, a.currency_code, a.balance, a.frozen_amount, "
            "       (a.balance - a.frozen_amount) AS available_amount, a.status, "
            "       a.account_alias, a.default_marker, "
            "       DATE_FORMAT(a.opened_at, '%Y-%m-%d %H:%i:%s') AS opened_at, "
            "       c.public_id AS card_public_id, c.card_no, c.status AS card_status "
            "FROM bank_account a LEFT JOIN bank_card c ON c.account_id = a.account_id "
            "WHERE a.public_id = ? AND a.user_id = ?",
            publicId, userId);
        if (r.empty())
            co_return failAuto(err::kForbidden, "无权访问该数据");
        const auto row = r[0];
        Json::Value data;
        data["public_id"] = row["public_id"].as<std::string>();
        data["account_no"] = mask::cardNo(row["account_no"].as<std::string>());
        data["currency_code"] = row["currency_code"].as<std::string>();
        data["balance"] = row["balance"].as<std::string>();
        data["frozen_amount"] = row["frozen_amount"].as<std::string>();
        data["available_amount"] = row["available_amount"].as<std::string>();
        data["status"] = row["status"].as<std::string>();
        data["account_alias"] = row["account_alias"].isNull() ? "" : row["account_alias"].as<std::string>();
        data["is_default"] = !row["default_marker"].isNull();
        data["opened_at"] = row["opened_at"].as<std::string>();
        if (!row["card_public_id"].isNull()) {
            Json::Value card;
            card["public_id"] = row["card_public_id"].as<std::string>();
            card["card_no"] = mask::cardNo(row["card_no"].as<std::string>());
            card["status"] = row["card_status"].as<std::string>();
            data["card"] = card;
        } else {
            data["card"] = Json::Value();
        }
        auto ap = co_await db->execSqlCoro(
            "SELECT biz_type, result FROM approval_record "
            "WHERE biz_id = (SELECT account_id FROM bank_account WHERE public_id = ?) "
            "AND result = 'PENDING'",
            publicId);
        Json::Value pending(Json::arrayValue);
        for (const auto& p : ap) pending.append(p["biz_type"].as<std::string>());
        data["pending_approvals"] = pending;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "account detail db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> setDefaultAlias(const drogon::HttpRequestPtr& req,
                                              const std::string& publicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string alias;
    bool setDefault = false;
    bool hasDefault = false;
    try {
        const auto& body = validate::jsonObject(req);
        alias = validate::optionalString(body, "account_alias", 32, "账户别名");
        const auto& d = body["is_default"];
        if (!d.isNull()) {
            if (!d.isBool()) throw validate::ValidationError("is_default 必须是布尔值");
            setDefault = d.asBool();
            hasDefault = true;
        }
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto res = co_await ownedAccountRow(tr, userId, publicId);
        if (res.empty())
            co_return failAuto(err::kForbidden, "无权访问该数据");
        const auto row = res[0];
        const int64_t accountId = row["account_id"].as<int64_t>();
        if (hasDefault && setDefault) {
            if (row["status"].as<std::string>() != "ACTIVE")
                co_return failAuto(err::kStatusInvalid, "仅正常状态账户可设为默认");
            co_await tr->execSqlCoro(
                "UPDATE bank_account SET default_marker = NULL WHERE user_id = ?", userId);
            co_await tr->execSqlCoro(
                "UPDATE bank_account SET default_marker = 1 WHERE account_id = ?", accountId);
        }
        co_await tr->execSqlCoro(
            "UPDATE bank_account SET account_alias = ? WHERE account_id = ?",
            alias.empty() ? std::optional<std::string>{} : std::optional<std::string>{alias},
            accountId);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "ACCOUNT_ALIAS";
        e.objectType = "ACCOUNT";
        e.objectId = publicId;
        e.afterValue = alias;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["updated"] = true;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "set default/alias db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> listCards(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto rows = co_await db::bankDb()->execSqlCoro(
            "SELECT c.public_id, c.card_no, c.status, "
            "       DATE_FORMAT(c.issued_at, '%Y-%m-%d %H:%i:%s') AS issued_at, "
            "       a.public_id AS account_public_id, a.account_no, a.currency_code, "
            "       a.status AS account_status "
            "FROM bank_card c JOIN bank_account a ON a.account_id = c.account_id "
            "WHERE a.user_id = ? ORDER BY c.issued_at ASC",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["card_no"] = mask::cardNo(row["card_no"].as<std::string>());
            item["status"] = row["status"].as<std::string>();
            item["issued_at"] = row["issued_at"].as<std::string>();
            item["account_public_id"] = row["account_public_id"].as<std::string>();
            item["account_no"] = mask::cardNo(row["account_no"].as<std::string>());
            item["currency_code"] = row["currency_code"].as<std::string>();
            item["account_status"] = row["account_status"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "list cards db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> revealCard(const drogon::HttpRequestPtr& req,
                                         const std::string& cardPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string tradePwd;
    try {
        const auto& body = validate::jsonObject(req);
        tradePwd = validate::requireString(body, "trade_password", 6, 6, "交易密码");
        for (unsigned char ch : tradePwd) {
            if (ch < '0' || ch > '9')
                throw validate::ValidationError("交易密码须为 6 位数字");
        }
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }

    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT c.card_no, a.account_no, a.currency_code "
            "FROM bank_card c JOIN bank_account a ON a.account_id = c.account_id "
            "WHERE c.public_id = ? AND a.user_id = ?",
            cardPublicId, userId);
        if (r.empty())
            co_return failAuto(err::kForbidden, "无权访问该数据");

        const int tv = co_await auth::verifyTradePassword(tr, userId, tradePwd);
        if (tv != 0) {
            // 事务内失败计数/锁定需落库
            co_await db::commit(std::move(tr));
            if (tv == err::kTradePwdError)
                co_return failAuto(err::kTradePwdError, "交易密码错误");
            if (tv == err::kUnauthorized)
                co_return failAuto(err::kUnauthorized, "交易密码已锁定，请稍后再试");
            if (tv == err::kNotFound)
                co_return failAuto(err::kBadRequest, "尚未设置交易密码，请先在安全中心设置");
            co_return failAuto(err::kInternalError, "交易密码校验异常");
        }

        const std::string cardNo = r[0]["card_no"].as<std::string>();
        const std::string accountNo = r[0]["account_no"].as<std::string>();
        const std::string currencyCode = r[0]["currency_code"].as<std::string>();

        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "CARD_REVEAL";
        e.objectType = "CARD";
        e.objectId = cardPublicId;
        e.beforeValue = "";
        e.afterValue = mask::cardNo(cardNo);
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);

        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");

        Json::Value data;
        data["card_no"] = cardNo;
        data["account_no"] = accountNo;
        data["currency_code"] = currencyCode;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "reveal card db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> lossCard(const drogon::HttpRequestPtr& req,
                                       const std::string& cardPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT c.card_id, c.status AS card_status, a.account_id, a.status AS acc_status, "
            "       a.public_id AS acc_public "
            "FROM bank_card c JOIN bank_account a ON a.account_id = c.account_id "
            "WHERE c.public_id = ? AND a.user_id = ? FOR UPDATE",
            cardPublicId, userId);
        if (r.empty())
            co_return failAuto(err::kForbidden, "无权访问该数据");
        if (r[0]["card_status"].as<std::string>() != "ACTIVE" ||
            r[0]["acc_status"].as<std::string>() != "ACTIVE")
            co_return failAuto(err::kStatusInvalid, "仅正常状态卡/账户可挂失");
        const int64_t accountId = r[0]["account_id"].as<int64_t>();
        co_await changeStatus(tr, accountId, "ACTIVE", "LOST", "用户挂失（即时生效）",
                              0, userId, true);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "CARD_LOSS";
        e.objectType = "CARD";
        e.objectId = cardPublicId;
        e.beforeValue = "ACTIVE";
        e.afterValue = "LOST";
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["status"] = "LOST";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "loss card db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
    catch (const std::runtime_error& e) {
        co_return failAuto(err::kStatusInvalid, e.what());
    }
}

drogon::Task<HttpResponsePtr> applyUnloss(const drogon::HttpRequestPtr& req,
                                          const std::string& cardPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string reason;
    try {
        const auto& body = validate::jsonObject(req);
        reason = validate::optionalString(body, "reason", 128, "解挂原因");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT a.account_id, a.public_id AS acc_public, a.status AS acc_status, "
            "       c.status AS card_status "
            "FROM bank_card c JOIN bank_account a ON a.account_id = c.account_id "
            "WHERE c.public_id = ? AND a.user_id = ? FOR UPDATE",
            cardPublicId, userId);
        if (r.empty())
            co_return failAuto(err::kForbidden, "无权访问该数据");
        if (r[0]["acc_status"].as<std::string>() != "LOST")
            co_return failAuto(err::kStatusInvalid, "仅挂失状态账户可申请解挂");
        const int64_t accountId = r[0]["account_id"].as<int64_t>();
        if (co_await hasPending(tr, "UNLOSS", accountId))
            co_return failAuto(err::kConflict, "已有待审核解挂申请");
        Json::Value detail;
        detail["reason"] = reason;
        detail["card_public_id"] = cardPublicId;
        Json::StreamWriterBuilder wb;
        wb["indentation"] = "";
        co_await insertApproval(tr, "UNLOSS", accountId, Json::writeString(wb, detail), userId);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "UNLOSS_APPLY";
        e.objectType = "ACCOUNT";
        e.objectId = r[0]["acc_public"].as<std::string>();
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["status"] = "PENDING";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "apply unloss db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> applyClose(const drogon::HttpRequestPtr& req,
                                         const std::string& accountPublicId)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string reason;
    try {
        const auto& body = validate::jsonObject(req);
        reason = validate::requireString(body, "reason", 1, 128, "销户原因");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto res = co_await ownedAccountRow(tr, userId, accountPublicId);
        if (res.empty())
            co_return failAuto(err::kForbidden, "无权访问该数据");
        const auto row = res[0];
        const int64_t accountId = row["account_id"].as<int64_t>();
        const std::string block = co_await closeBlockReason(tr, accountId);
        if (!block.empty())
            co_return failAuto(err::kStatusInvalid, block);
        if (co_await hasPending(tr, "CLOSE_ACCOUNT", accountId))
            co_return failAuto(err::kConflict, "已有待审核销户申请");
        Json::Value detail;
        detail["reason"] = reason;
        Json::StreamWriterBuilder wb;
        wb["indentation"] = "";
        co_await insertApproval(tr, "CLOSE_ACCOUNT", accountId, Json::writeString(wb, detail), userId);
        audit::Entry e;
        e.operatorId = userId;
        e.operatorRole = "USER";
        e.actionType = "CLOSE_APPLY";
        e.objectType = "ACCOUNT";
        e.objectId = accountPublicId;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["status"] = "PENDING";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "apply close db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 管理侧：账户列表 / 冻结（即时+原因必填）/ 解冻发起（走审核）
// =====================================================================
drogon::Task<HttpResponsePtr> adminList(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string keyword, status;
    try {
        pg = Paging::fromRequest(req);
        keyword = req->getParameter("keyword");
        if (keyword.size() > 32)
            throw validate::ValidationError("搜索词过长");
        status = validate::queryEnum(req, "status",
                                     {"ACTIVE", "FROZEN", "LOST", "CLOSED"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        const std::string like = "%" + keyword + "%";
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM bank_account a JOIN `user` u ON u.user_id = a.user_id "
            "WHERE (a.account_no LIKE ? OR u.username LIKE ?) AND (a.status = ? OR ? = '')",
            like, like, status, status);
        const int64_t total = c[0]["n"].as<int64_t>();
        auto rows = co_await db->execSqlCoro(
            "SELECT a.public_id, a.account_no, a.currency_code, a.balance, a.frozen_amount, "
            "       (a.balance - a.frozen_amount) AS available_amount, a.status, a.account_alias, "
            "       a.default_marker, DATE_FORMAT(a.opened_at, '%Y-%m-%d %H:%i:%s') AS opened_at, "
            "       u.username, u.public_id AS user_public_id "
            "FROM bank_account a JOIN `user` u ON u.user_id = a.user_id "
            "WHERE (a.account_no LIKE ? OR u.username LIKE ?) AND (a.status = ? OR ? = '') "
            "ORDER BY a.opened_at DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            like, like, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["account_no"] = mask::cardNo(row["account_no"].as<std::string>());
            item["currency_code"] = row["currency_code"].as<std::string>();
            item["balance"] = row["balance"].as<std::string>();
            item["frozen_amount"] = row["frozen_amount"].as<std::string>();
            item["available_amount"] = row["available_amount"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["account_alias"] = row["account_alias"].isNull() ? "" : row["account_alias"].as<std::string>();
            item["is_default"] = !row["default_marker"].isNull();
            item["opened_at"] = row["opened_at"].as<std::string>();
            item["username"] = row["username"].as<std::string>();
            item["user_public_id"] = row["user_public_id"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, total, pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin accounts db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> freeze(const drogon::HttpRequestPtr& req,
                                     const std::string& accountPublicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string reason;
    try {
        const auto& body = validate::jsonObject(req);
        reason = validate::requireString(body, "reason", 1, 255, "冻结原因");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT account_id, status FROM bank_account WHERE public_id = ? FOR UPDATE",
            accountPublicId);
        if (r.empty())
            co_return failAuto(err::kNotFound, "账户不存在");
        const int64_t accountId = r[0]["account_id"].as<int64_t>();
        const std::string from = r[0]["status"].as<std::string>();
        if (from != "ACTIVE")
            co_return failAuto(err::kStatusInvalid, "仅正常状态账户可冻结");
        co_await changeStatus(tr, accountId, "ACTIVE", "FROZEN", reason, 0, operatorId, true);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "ACCOUNT_FREEZE";
        e.objectType = "ACCOUNT";
        e.objectId = accountPublicId;
        e.beforeValue = from;
        e.afterValue = "FROZEN";
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["status"] = "FROZEN";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "freeze db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
    catch (const std::runtime_error& e) {
        co_return failAuto(err::kStatusInvalid, e.what());
    }
}

drogon::Task<HttpResponsePtr> initUnfreeze(const drogon::HttpRequestPtr& req,
                                           const std::string& accountPublicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    std::string reason;
    try {
        const auto& body = validate::jsonObject(req);
        reason = validate::requireString(body, "reason", 1, 255, "解冻原因");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT account_id, status FROM bank_account WHERE public_id = ? FOR UPDATE",
            accountPublicId);
        if (r.empty())
            co_return failAuto(err::kNotFound, "账户不存在");
        if (r[0]["status"].as<std::string>() != "FROZEN")
            co_return failAuto(err::kStatusInvalid, "仅冻结状态账户可发起解冻");
        const int64_t accountId = r[0]["account_id"].as<int64_t>();
        if (co_await hasPending(tr, "UNFREEZE", accountId))
            co_return failAuto(err::kConflict, "已有待审核解冻申请");
        Json::Value detail;
        detail["reason"] = reason;
        Json::StreamWriterBuilder wb;
        wb["indentation"] = "";
        co_await insertApproval(tr, "UNFREEZE", accountId, Json::writeString(wb, detail), operatorId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "UNFREEZE_APPLY";
        e.objectType = "ACCOUNT";
        e.objectId = accountPublicId;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["status"] = "PENDING";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "init unfreeze db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::account