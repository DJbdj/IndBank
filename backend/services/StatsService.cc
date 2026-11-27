#include "services/StatsService.h"

#include "common/ApiResponse.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"

namespace bank::stats {

using drogon::HttpResponsePtr;

namespace {

bool isDate10(const std::string& s)
{
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (s[i] < '0' || s[i] > '9') return false;
    const int mo = (s[5] - '0') * 10 + (s[6] - '0');
    const int dy = (s[8] - '0') * 10 + (s[9] - '0');
    return mo >= 1 && mo <= 12 && dy >= 1 && dy <= 31;
}

// 缺省区间：近 30 天（含今天）
drogon::Task<std::pair<std::string, std::string>> dateRange(
    const drogon::HttpRequestPtr& req)
{
    std::string start = req->getParameter("start_date");
    std::string end = req->getParameter("end_date");
    if (!start.empty() && !isDate10(start))
        throw validate::ValidationError("开始日期格式须为 YYYY-MM-DD");
    if (!end.empty() && !isDate10(end))
        throw validate::ValidationError("结束日期格式须为 YYYY-MM-DD");
    auto db = db::bankDb();
    if (end.empty()) {
        auto r = co_await db->execSqlCoro("SELECT DATE_FORMAT(CURDATE(), '%Y-%m-%d') AS d");
        end = r[0]["d"].as<std::string>();
    }
    if (start.empty()) {
        auto r = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(DATE_SUB(?, INTERVAL 29 DAY), '%Y-%m-%d') AS d", end);
        start = r[0]["d"].as<std::string>();
    }
    if (start > end)
        throw validate::ValidationError("开始日期不得晚于结束日期");
    co_return std::make_pair(start, end);
}

}  // namespace

// =====================================================================
// 交易统计：收支趋势（按日）+ 分类汇总（≥3 种展现的前端数据源）
// 收=账户 CREDIT 类交易；支=DEBIT 类；信用卡消费单列（D7 无流水，按 transaction 计）
// =====================================================================
drogon::Task<HttpResponsePtr> transactionStats(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    std::pair<std::string, std::string> range;
    try {
        range = co_await dateRange(req);
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    const std::string& start = range.first;
    const std::string& end = range.second;
    try {
        auto db = db::bankDb();
        // 按日收支（CNY 口径；其余币种单列汇总避免混加）
        auto trend = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(txn_time, '%Y-%m-%d') AS d, "
            "  IFNULL(SUM(CASE WHEN txn_type IN ('DEMO_DEPOSIT','INTEREST','DEPOSIT_OUT',"
            "    'WM_REDEEM','FUND_REDEEM','CRYPTO_SELL') THEN amount ELSE 0 END), 0) AS income, "
            "  IFNULL(SUM(CASE WHEN txn_type IN ('TRANSFER','PAYMENT','CARD_PAY','DEPOSIT_IN',"
            "    'WM_BUY','FUND_SUB','CRYPTO_BUY','CARD_REPAY') THEN amount ELSE 0 END), 0) AS expense, "
            "  COUNT(*) AS cnt "
            "FROM `transaction` "
            "WHERE user_id = ? AND status = 'SUCCESS' AND currency_code = 'CNY' "
            "AND DATE(txn_time) BETWEEN ? AND ? "
            "GROUP BY DATE_FORMAT(txn_time, '%Y-%m-%d') ORDER BY d",
            userId, start, end);
        Json::Value trendList(Json::arrayValue);
        for (const auto& row : trend) {
            Json::Value item;
            item["date"] = row["d"].as<std::string>();
            item["income"] = row["income"].as<std::string>();
            item["expense"] = row["expense"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            trendList.append(item);
        }
        // 分类汇总（支出侧；饼图/柱状数据源）
        auto byType = co_await db->execSqlCoro(
            "SELECT txn_type, COUNT(*) AS cnt, IFNULL(SUM(amount), 0) AS total "
            "FROM `transaction` "
            "WHERE user_id = ? AND status = 'SUCCESS' AND currency_code = 'CNY' "
            "AND txn_type IN ('TRANSFER','PAYMENT','CARD_PAY','DEPOSIT_IN','WM_BUY',"
            "  'FUND_SUB','CRYPTO_BUY','CARD_REPAY') "
            "AND DATE(txn_time) BETWEEN ? AND ? "
            "GROUP BY txn_type ORDER BY SUM(amount) DESC",
            userId, start, end);
        Json::Value typeList(Json::arrayValue);
        for (const auto& row : byType) {
            Json::Value item;
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["total"] = row["total"].as<std::string>();
            typeList.append(item);
        }
        // 商户消费 TOP（消费分类柱状第二维度）
        auto byMerchant = co_await db->execSqlCoro(
            "SELECT counterparty_snapshot AS name, COUNT(*) AS cnt, "
            "       IFNULL(SUM(amount), 0) AS total "
            "FROM `transaction` "
            "WHERE user_id = ? AND status = 'SUCCESS' AND txn_type IN ('PAYMENT','CARD_PAY') "
            "AND DATE(txn_time) BETWEEN ? AND ? "
            "GROUP BY counterparty_snapshot ORDER BY SUM(amount) DESC LIMIT 10",
            userId, start, end);
        Json::Value merchantList(Json::arrayValue);
        for (const auto& row : byMerchant) {
            Json::Value item;
            item["merchant_name"] = row["name"].isNull() ? "未知商户"
                                                         : row["name"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["total"] = row["total"].as<std::string>();
            merchantList.append(item);
        }
        auto totals = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS cnt, IFNULL(SUM(amount), 0) AS total "
            "FROM `transaction` WHERE user_id = ? AND status = 'SUCCESS' "
            "AND DATE(txn_time) BETWEEN ? AND ?",
            userId, start, end);
        Json::Value data;
        data["start_date"] = start;
        data["end_date"] = end;
        data["total_count"] = totals[0]["cnt"].as<int>();
        data["trend"] = trendList;
        data["by_type"] = typeList;
        data["by_merchant"] = merchantList;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "stats transactions db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 投资收益（存款利息 / 理财 / 基金；已实现与浮动分列 BR-STAT-01）
// =====================================================================
drogon::Task<HttpResponsePtr> investmentStats(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        // 存款：已入账利息合计（含定期/提前/活期季度）
        auto dep = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(i.interest_amount), 0) AS realized, COUNT(*) AS cnt "
            "FROM interest_record i "
            "JOIN bank_account a ON a.account_id = i.account_id "
            "WHERE a.user_id = ? AND i.status = 'POSTED'",
            userId);
        // 理财：已实现（PAID）+ 浮动（HOLDING 按日计提口径）
        auto wmPaid = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(i.amount), 0) AS realized "
            "FROM wealth_income i JOIN wealth_order o ON o.order_id = i.order_id "
            "WHERE o.user_id = ? AND i.status = 'PAID'",
            userId);
        auto wmFloat = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(ROUND(w.principal * o.annual_yield_snapshot "
            "  * GREATEST(0, DATEDIFF(LEAST(CURDATE(), w.maturity_date), w.start_date)) / 365, 2)), 0) "
            "  AS floating, IFNULL(SUM(w.principal), 0) AS principal "
            "FROM wealth_position w JOIN wealth_order o ON o.order_id = w.order_id "
            "WHERE w.user_id = ? AND w.status = 'HOLDING'",
            userId);
        // 基金：已实现（赎回订单 realized_income 合计）+ 浮动（(最新净值−均本)×份额）
        auto fdReal = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(realized_income), 0) AS realized FROM fund_order "
            "WHERE user_id = ? AND direction = 'REDEEM' AND status = 'REDEEMED'",
            userId);
        auto fdFloat = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(ROUND((n.unit_nav - p.avg_cost) * p.units, 2)), 0) AS floating, "
            "       IFNULL(SUM(ROUND(p.units * n.unit_nav, 2)), 0) AS market_value "
            "FROM fund_position p "
            "LEFT JOIN fund_nav n ON n.fund_id = p.fund_id "
            "  AND n.nav_date = (SELECT MAX(nav_date) FROM fund_nav WHERE fund_id = p.fund_id) "
            "WHERE p.user_id = ? AND p.status = 'HOLDING'",
            userId);
        Json::Value data;
        Json::Value deposit;
        deposit["realized"] = dep[0]["realized"].as<std::string>();
        deposit["record_count"] = dep[0]["cnt"].as<int>();
        data["deposit"] = deposit;
        Json::Value wealth;
        wealth["realized"] = wmPaid[0]["realized"].as<std::string>();
        wealth["floating"] = wmFloat[0]["floating"].as<std::string>();
        wealth["holding_principal"] = wmFloat[0]["principal"].as<std::string>();
        data["wealth"] = wealth;
        Json::Value fund;
        fund["realized"] = fdReal[0]["realized"].as<std::string>();
        fund["floating"] = fdFloat[0]["floating"].as<std::string>();
        fund["market_value"] = fdFloat[0]["market_value"].as<std::string>();
        data["fund"] = fund;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "stats investment db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 信用卡账单统计（月度消费/还款趋势 + 账单状态汇总）
// =====================================================================
drogon::Task<HttpResponsePtr> creditCardStats(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto monthly = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(txn_time, '%Y-%m') AS m, txn_type, "
            "       COUNT(*) AS cnt, IFNULL(SUM(amount), 0) AS total "
            "FROM `transaction` "
            "WHERE user_id = ? AND status = 'SUCCESS' AND txn_type IN ('CARD_PAY','CARD_REPAY') "
            "AND txn_time >= DATE_SUB(CURDATE(), INTERVAL 12 MONTH) "
            "GROUP BY DATE_FORMAT(txn_time, '%Y-%m'), txn_type ORDER BY m",
            userId);
        Json::Value monthlyList(Json::arrayValue);
        for (const auto& row : monthly) {
            Json::Value item;
            item["month"] = row["m"].as<std::string>();
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["total"] = row["total"].as<std::string>();
            monthlyList.append(item);
        }
        auto billAgg = co_await db->execSqlCoro(
            "SELECT b.status, COUNT(*) AS cnt, IFNULL(SUM(b.bill_amount), 0) AS billed, "
            "       IFNULL(SUM(b.unpaid_amount), 0) AS unpaid "
            "FROM credit_card_bill b JOIN credit_card c ON c.card_id = b.card_id "
            "WHERE c.user_id = ? GROUP BY b.status",
            userId);
        Json::Value billList(Json::arrayValue);
        for (const auto& row : billAgg) {
            Json::Value item;
            item["status"] = row["status"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["billed"] = row["billed"].as<std::string>();
            item["unpaid"] = row["unpaid"].as<std::string>();
            billList.append(item);
        }
        auto limits = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(total_limit), 0) AS total, IFNULL(SUM(used_limit), 0) AS used "
            "FROM credit_card WHERE user_id = ? AND status <> 'CLOSED'",
            userId);
        Json::Value data;
        data["monthly"] = monthlyList;
        data["bills_by_status"] = billList;
        data["total_limit"] = limits[0]["total"].as<std::string>();
        data["used_limit"] = limits[0]["used"].as<std::string>();
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "stats credit db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 全行业务统计（管理端概览；不含敏感明细）
// =====================================================================
drogon::Task<HttpResponsePtr> adminStats(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto users = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS total, SUM(status = 'ACTIVE') AS active FROM `user`");
        auto accounts = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS total, SUM(status = 'ACTIVE') AS active FROM bank_account");
        auto txn = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS total, "
            "  SUM(DATE(txn_time) = CURDATE()) AS today, "
            "  IFNULL(SUM(CASE WHEN DATE(txn_time) = CURDATE() AND status = 'SUCCESS' "
            "    THEN amount ELSE 0 END), 0) AS today_amount "
            "FROM `transaction`");
        auto byType = co_await db->execSqlCoro(
            "SELECT txn_type, COUNT(*) AS cnt, IFNULL(SUM(amount), 0) AS total "
            "FROM `transaction` WHERE status = 'SUCCESS' "
            "GROUP BY txn_type ORDER BY cnt DESC");
        Json::Value typeList(Json::arrayValue);
        for (const auto& row : byType) {
            Json::Value item;
            item["txn_type"] = row["txn_type"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["total"] = row["total"].as<std::string>();
            typeList.append(item);
        }
        auto trend = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(txn_time, '%Y-%m-%d') AS d, COUNT(*) AS cnt, "
            "       IFNULL(SUM(amount), 0) AS total "
            "FROM `transaction` WHERE status = 'SUCCESS' "
            "AND txn_time >= DATE_SUB(CURDATE(), INTERVAL 13 DAY) "
            "GROUP BY DATE_FORMAT(txn_time, '%Y-%m-%d') ORDER BY d");
        Json::Value trendList(Json::arrayValue);
        for (const auto& row : trend) {
            Json::Value item;
            item["date"] = row["d"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["total"] = row["total"].as<std::string>();
            trendList.append(item);
        }
        auto pending = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM approval_record WHERE result = 'PENDING'");
        auto cards = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS total, SUM(status = 'ACTIVE') AS active FROM credit_card");
        auto deposits = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS active, IFNULL(SUM(principal), 0) AS principal "
            "FROM deposit_contract WHERE status = 'ACTIVE'");
        Json::Value data;
        data["users_total"] = users[0]["total"].as<int>();
        data["users_active"] = users[0]["active"].as<int>();
        data["accounts_total"] = accounts[0]["total"].as<int>();
        data["accounts_active"] = accounts[0]["active"].as<int>();
        data["txn_total"] = txn[0]["total"].as<int>();
        data["txn_today"] = txn[0]["today"].as<int>();
        data["txn_today_amount"] = txn[0]["today_amount"].as<std::string>();
        data["pending_approvals"] = pending[0]["n"].as<int>();
        data["credit_cards_total"] = cards[0]["total"].as<int>();
        data["credit_cards_active"] = cards[0]["active"].isNull() ? 0 : cards[0]["active"].as<int>();
        data["deposit_active_count"] = deposits[0]["active"].as<int>();
        data["deposit_active_principal"] = deposits[0]["principal"].as<std::string>();
        data["by_type"] = typeList;
        data["daily_trend"] = trendList;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "admin stats db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::stats