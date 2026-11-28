#include "services/StatsService.h"

#include "common/ApiResponse.h"
#include "common/Decimal.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/AuthService.h"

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
            "AND txn_time >= ? AND txn_time < DATE_ADD(?, INTERVAL 1 DAY) "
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
            "AND txn_time >= ? AND txn_time < DATE_ADD(?, INTERVAL 1 DAY) "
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
            "AND txn_time >= ? AND txn_time < DATE_ADD(?, INTERVAL 1 DAY) "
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
            "AND txn_time >= ? AND txn_time < DATE_ADD(?, INTERVAL 1 DAY)",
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

// =====================================================================
// CP8（B8b）总资产分块（BR-STAT-02 / PP-08）：
//   ① CNY 活期余额 ② 外币余额折 CNY（最新牌价现汇卖出价口径，注明汇率时间）
//   ③ 定期本金 ④ 理财持仓本金 ⑤ 基金市值 ⑥ 加密模拟市值
//   分块呈现不重复计入；总额 = 各块之和（SQL DECIMAL）。
// =====================================================================
drogon::Task<HttpResponsePtr> assetStats(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        // ① CNY 活期
        auto cny = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(balance), 0) AS total FROM bank_account "
            "WHERE user_id = ? AND currency_code = 'CNY' AND status <> 'CLOSED'",
            userId);
        // ② 外币折 CNY：现汇卖出价（PP-08 口径）；无牌价币种单列不折算
        auto forex = co_await db->execSqlCoro(
            "SELECT a.currency_code, a.balance, i.norm_spot_sell, "
            "       ROUND(a.balance * i.norm_spot_sell, 2) AS cny_value "
            "FROM bank_account a "
            "LEFT JOIN fx_rate_item i ON i.currency_code = a.currency_code "
            "  AND i.batch_id = (SELECT batch_id FROM v_latest_fx_batch LIMIT 1) "
            "WHERE a.user_id = ? AND a.currency_code <> 'CNY' AND a.status <> 'CLOSED' "
            "AND a.balance <> 0",
            userId);
        Json::Value forexList(Json::arrayValue);
        for (const auto& row : forex) {
            Json::Value item;
            item["currency_code"] = row["currency_code"].as<std::string>();
            item["balance"] = row["balance"].as<std::string>();
            item["rate"] = row["norm_spot_sell"].isNull() ? Json::Value()
                             : Json::Value(row["norm_spot_sell"].as<std::string>());
            item["cny_value"] = row["cny_value"].isNull() ? Json::Value()
                                  : Json::Value(row["cny_value"].as<std::string>());
            forexList.append(item);
        }
        auto forexBatch = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(published_at, '%Y-%m-%d %H:%i:%s') AS t "
            "FROM v_latest_fx_batch LIMIT 1");
        // ③ 定期本金（存续）
        auto dep = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(principal), 0) AS total FROM deposit_contract "
            "WHERE user_id = ? AND status = 'ACTIVE'",
            userId);
        // ④ 理财持仓本金
        auto wm = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(principal), 0) AS total FROM wealth_position "
            "WHERE user_id = ? AND status = 'HOLDING'",
            userId);
        // ⑤ 基金市值
        auto fd = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(ROUND(p.units * n.unit_nav, 2)), 0) AS total "
            "FROM fund_position p "
            "LEFT JOIN fund_nav n ON n.fund_id = p.fund_id "
            "  AND n.nav_date = (SELECT MAX(nav_date) FROM fund_nav WHERE fund_id = p.fund_id) "
            "WHERE p.user_id = ? AND p.status = 'HOLDING'",
            userId);
        // ⑥ 加密模拟市值
        auto cr = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(ROUND(p.quantity * lp.cny_reference_price, 2)), 0) AS total "
            "FROM crypto_position p "
            "LEFT JOIN v_latest_crypto_price lp ON lp.asset_id = p.asset_id "
            "WHERE p.user_id = ? AND p.status = 'HOLDING'",
            userId);
        // 外币折算合计（仅可折算部分）
        auto forexSum = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(ROUND(a.balance * i.norm_spot_sell, 2)), 0) AS total "
            "FROM bank_account a "
            "JOIN fx_rate_item i ON i.currency_code = a.currency_code "
            "  AND i.batch_id = (SELECT batch_id FROM v_latest_fx_batch LIMIT 1) "
            "WHERE a.user_id = ? AND a.currency_code <> 'CNY' AND a.status <> 'CLOSED'",
            userId);
        auto total = co_await db->execSqlCoro(
            "SELECT CAST(? AS DECIMAL(18,2)) + CAST(? AS DECIMAL(18,2)) "
            "     + CAST(? AS DECIMAL(18,2)) + CAST(? AS DECIMAL(18,2)) "
            "     + CAST(? AS DECIMAL(18,2)) + CAST(? AS DECIMAL(18,2)) AS total",
            cny[0]["total"].as<std::string>(), forexSum[0]["total"].as<std::string>(),
            dep[0]["total"].as<std::string>(), wm[0]["total"].as<std::string>(),
            fd[0]["total"].as<std::string>(), cr[0]["total"].as<std::string>());
        Json::Value data;
        data["cny_balance"] = cny[0]["total"].as<std::string>();
        data["forex_cny_value"] = forexSum[0]["total"].as<std::string>();
        data["forex_accounts"] = forexList;
        data["forex_rate_time"] = forexBatch.empty() ? Json::Value()
                                    : Json::Value(forexBatch[0]["t"].as<std::string>());
        data["deposit_principal"] = dep[0]["total"].as<std::string>();
        data["wealth_principal"] = wm[0]["total"].as<std::string>();
        data["fund_market_value"] = fd[0]["total"].as<std::string>();
        data["crypto_market_value"] = cr[0]["total"].as<std::string>();
        data["total_cny_equivalent"] = total[0]["total"].as<std::string>();
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "asset stats db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 外汇兑换统计（近 12 月按方向/币种聚合 + 累计笔数金额）
// =====================================================================
drogon::Task<HttpResponsePtr> fxStats(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto byCcy = co_await db->execSqlCoro(
            "SELECT o.from_currency, o.to_currency, COUNT(*) AS cnt, "
            "       IFNULL(SUM(o.cny_equivalent), 0) AS cny_total "
            "FROM fx_order o WHERE o.user_id = ? AND o.status = 'SUCCESS' "
            "GROUP BY o.from_currency, o.to_currency",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : byCcy) {
            Json::Value item;
            item["from_currency"] = row["from_currency"].as<std::string>();
            item["to_currency"] = row["to_currency"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["cny_total"] = row["cny_total"].as<std::string>();
            list.append(item);
        }
        auto monthly = co_await db->execSqlCoro(
            "SELECT DATE_FORMAT(created_at, '%Y-%m') AS m, COUNT(*) AS cnt, "
            "       IFNULL(SUM(cny_equivalent), 0) AS cny_total "
            "FROM fx_order WHERE user_id = ? AND status = 'SUCCESS' "
            "AND created_at >= DATE_SUB(CURDATE(), INTERVAL 12 MONTH) "
            "GROUP BY DATE_FORMAT(created_at, '%Y-%m') ORDER BY m",
            userId);
        Json::Value mList(Json::arrayValue);
        for (const auto& row : monthly) {
            Json::Value item;
            item["month"] = row["m"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["cny_total"] = row["cny_total"].as<std::string>();
            mList.append(item);
        }
        Json::Value data;
        data["by_currency_pair"] = list;
        data["monthly"] = mList;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "fx stats db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 加密资产统计（买卖笔数金额 + 已实现/浮动分列 BR-STAT-01）
// =====================================================================
drogon::Task<HttpResponsePtr> cryptoStats(const drogon::HttpRequestPtr& req)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = db::bankDb();
        auto byAsset = co_await db->execSqlCoro(
            "SELECT a.asset_code, o.direction, COUNT(*) AS cnt, "
            "       IFNULL(SUM(o.cny_amount), 0) AS cny_total "
            "FROM crypto_order o JOIN crypto_asset a ON a.asset_id = o.asset_id "
            "WHERE o.user_id = ? AND o.status = 'SUCCESS' "
            "GROUP BY a.asset_code, o.direction",
            userId);
        Json::Value list(Json::arrayValue);
        for (const auto& row : byAsset) {
            Json::Value item;
            item["asset_code"] = row["asset_code"].as<std::string>();
            item["direction"] = row["direction"].as<std::string>();
            item["count"] = row["cnt"].as<int>();
            item["cny_total"] = row["cny_total"].as<std::string>();
            list.append(item);
        }
        auto income = co_await db->execSqlCoro(
            "SELECT IFNULL(SUM(p.realized_income), 0) AS realized, "
            "       IFNULL(SUM(ROUND((lp.cny_reference_price - p.avg_cost) * p.quantity, 2)), 0) AS floating "
            "FROM crypto_position p "
            "LEFT JOIN v_latest_crypto_price lp ON lp.asset_id = p.asset_id "
            "WHERE p.user_id = ?",
            userId);
        Json::Value data;
        data["by_asset"] = list;
        data["realized_total"] = income[0]["realized"].as<std::string>();
        data["floating_total"] = income[0]["floating"].as<std::string>();
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "crypto stats db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// CP8（B9）系统参数（FR-ADM-08：范围内调整 + 审计；value_range 如 "10-60"）
// =====================================================================
drogon::Task<HttpResponsePtr> systemConfig(const drogon::HttpRequestPtr& req)
{
    (void)req;
    try {
        auto db = db::bankDb();
        auto rows = co_await db->execSqlCoro(
            "SELECT config_key, config_value, value_type, value_range, description, "
            "       DATE_FORMAT(updated_at, '%Y-%m-%d %H:%i:%s') AS updated_at "
            "FROM system_config ORDER BY config_key");
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["config_key"] = row["config_key"].as<std::string>();
            item["config_value"] = row["config_value"].as<std::string>();
            item["value_type"] = row["value_type"].as<std::string>();
            item["value_range"] = row["value_range"].isNull() ? ""
                                    : row["value_range"].as<std::string>();
            item["description"] = row["description"].isNull() ? ""
                                    : row["description"].as<std::string>();
            item["updated_at"] = row["updated_at"].as<std::string>();
            list.append(item);
        }
        Json::Value data;
        data["list"] = list;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "system config db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> updateConfig(const drogon::HttpRequestPtr& req,
                                           const std::string& key)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string value;
    try {
        const auto& body = validate::jsonObject(req);
        value = validate::requireString(body, "config_value", 1, 255, "参数值");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto r = co_await tr->execSqlCoro(
            "SELECT config_key, config_value, value_type, value_range "
            "FROM system_config WHERE config_key = ? FOR UPDATE",
            key);
        if (r.empty()) {
            tr->rollback();
            co_return failAuto(err::kNotFound, "参数不存在");
        }
        const std::string type = r[0]["value_type"].as<std::string>();
        const std::string range = r[0]["value_range"].isNull() ? ""
                                    : r[0]["value_range"].as<std::string>();
        if (range == "固定") {
            tr->rollback();
            co_return failAuto(err::kBadRequest, "该参数为固定值，不可调整");
        }
        // 类型与范围校验（INT: min-max；DECIMAL: min-max；STRING: 原样）
        if (type == "INT") {
            if (!decimal::isValid(value, 9, 0)) {
                tr->rollback();
                co_return failAuto(err::kBadRequest, "参数值须为整数");
            }
            const auto dash = range.find('-');
            if (dash != std::string::npos) {
                const std::string lo = range.substr(0, dash);
                const std::string hi = range.substr(dash + 1);
                auto chk = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,0)) BETWEEN CAST(? AS DECIMAL(18,0)) "
                    "        AND CAST(? AS DECIMAL(18,0))) AS ok",
                    value, lo, hi);
                if (chk[0]["ok"].as<int>() == 0) {
                    tr->rollback();
                    co_return failAuto(err::kBadRequest, "参数值须在范围 " + range + " 内");
                }
            }
        } else if (type == "DECIMAL") {
            if (!decimal::isValid(value, 9, 6)) {
                tr->rollback();
                co_return failAuto(err::kBadRequest, "参数值须为数字（最多 6 位小数）");
            }
            const auto dash = range.find('-');
            if (dash != std::string::npos) {
                const std::string lo = range.substr(0, dash);
                const std::string hi = range.substr(dash + 1);
                auto chk = co_await tr->execSqlCoro(
                    "SELECT (CAST(? AS DECIMAL(18,6)) BETWEEN CAST(? AS DECIMAL(18,6)) "
                    "        AND CAST(? AS DECIMAL(18,6))) AS ok",
                    value, lo, hi);
                if (chk[0]["ok"].as<int>() == 0) {
                    tr->rollback();
                    co_return failAuto(err::kBadRequest, "参数值须在范围 " + range + " 内");
                }
            }
        }
        const std::string before = r[0]["config_value"].as<std::string>();
        co_await tr->execSqlCoro(
            "UPDATE system_config SET config_value = ?, updated_by = ? WHERE config_key = ?",
            value, operatorId, key);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "SYSTEM_CONFIG_UPDATE";
        e.objectType = "SYSTEM_CONFIG";
        e.objectId = key;
        e.beforeValue = before;
        e.afterValue = value;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed)
            co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["config_key"] = key;
        data["config_value"] = value;
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "system config update db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::stats