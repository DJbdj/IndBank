#include "services/BatchService.h"

#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Numbers.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AuditService.h"
#include "services/AuthService.h"

#include <map>

namespace bank::batch {

using drogon::HttpResponsePtr;

namespace {

bool isDate10(const std::string& s)
{
    if (s.size() != 10 || s[4] != '-' || s[7] != '-') return false;
    for (size_t i : {0, 1, 2, 3, 5, 6, 8, 9})
        if (s[i] < '0' || s[i] > '9') return false;
    const int yr = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    const int mo = (s[5] - '0') * 10 + (s[6] - '0');
    const int dy = (s[8] - '0') * 10 + (s[9] - '0');
    if (mo < 1 || mo > 12 || dy < 1) return false;
    // MariaDB STR_TO_DATE/DATE_FORMAT 对 2026-02-30 原样归一化保留（实测），
    // 日期合法性必须在应用层判定（含闰年）
    static const int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int maxDay = kDays[mo - 1];
    if (mo == 2 && ((yr % 4 == 0 && yr % 100 != 0) || yr % 400 == 0)) maxDay = 29;
    return dy <= maxDay;
}

// 类型 → 存储过程（CP2 框架注册表；C4/C5 采集任务后续批次接入）
struct JobSpec {
    const char* sp;          // nullptr = 尚未开放
    const char* label;
};

const std::map<std::string, JobSpec>& jobSpecs()
{
    static const std::map<std::string, JobSpec> m = {
        {"DEPOSIT_MATURITY", {"sp_settle_deposit_maturity", "定期存款到期结息"}},
        {"DEMAND_INTEREST", {"sp_settle_demand_interest", "活期季度结息"}},
        {"WEALTH_MATURITY", {"sp_settle_wealth_maturity", "理财到期兑付"}},
        {"CREDIT_BILL", {"sp_generate_credit_card_bill", "信用卡账单出账"}},
        {"IDEM_CLEANUP", {"sp_cleanup_idempotency", "幂等记录清理"}},
        {"LIMIT_RESET", {nullptr, "限额日重置（惰性口径 D9，无需批量）"}},
        {"FX_COLLECT", {nullptr, "外汇行情采集（C4 批次开放）"}},
        {"CRYPTO_COLLECT", {nullptr, "加密行情采集（C5 批次开放）"}},
    };
    return m;
}

std::string attrStr(const drogon::HttpRequestPtr& req, const char* key)
{
    return req->attributes()->get<std::string>(key);
}

}  // namespace

// =====================================================================
// 任务列表（分页 + job_type/status 筛选）
// =====================================================================
drogon::Task<HttpResponsePtr> listJobs(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string jobType, status;
    try {
        pg = Paging::fromRequest(req);
        jobType = req->getParameter("job_type");
        if (!jobType.empty() && jobSpecs().count(jobType) == 0)
            co_return failAuto(err::kBadRequest, "任务类型取值不合法");
        status = validate::queryEnum(req, "status",
                                     {"RUNNING", "SUCCESS", "FAILED", "PARTIAL"}, "状态筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM batch_job "
            "WHERE (job_type = ? OR ? = '') AND (status = ? OR ? = '')",
            jobType, jobType, status, status);
        auto rows = co_await db->execSqlCoro(
            "SELECT public_id, job_no, job_type, DATE_FORMAT(biz_date, '%Y-%m-%d') AS biz_date, "
            "       status, total_count, success_count, fail_count, retry_count, "
            "       DATE_FORMAT(started_at, '%Y-%m-%d %H:%i:%s') AS started_at, "
            "       DATE_FORMAT(finished_at, '%Y-%m-%d %H:%i:%s') AS finished_at "
            "FROM batch_job "
            "WHERE (job_type = ? OR ? = '') AND (status = ? OR ? = '') "
            "ORDER BY job_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            jobType, jobType, status, status);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["job_no"] = row["job_no"].as<std::string>();
            item["job_type"] = row["job_type"].as<std::string>();
            item["biz_date"] = row["biz_date"].as<std::string>();
            item["status"] = row["status"].as<std::string>();
            item["total_count"] = row["total_count"].as<int>();
            item["success_count"] = row["success_count"].as<int>();
            item["fail_count"] = row["fail_count"].as<int>();
            item["retry_count"] = row["retry_count"].as<int>();
            item["started_at"] = row["started_at"].as<std::string>();
            item["finished_at"] = row["finished_at"].isNull()
                                      ? Json::Value() : Json::Value(row["finished_at"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "batch list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

// =====================================================================
// 触发批量任务（管理员指定业务日期；UK(type,biz_date) 防重复；
// FAILED/PARTIAL 可重试 ≤3 次，SP 按对象幂等跳过已处理项）
// =====================================================================
drogon::Task<HttpResponsePtr> runJob(const drogon::HttpRequestPtr& req,
                                     const std::string& jobType)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = attrStr(req, "requestId");
    const auto& specs = jobSpecs();
    auto it = specs.find(jobType);
    if (it == specs.end())
        co_return failAuto(err::kBadRequest, "任务类型取值不合法");
    if (it->second.sp == nullptr)
        co_return failAuto(err::kStatusInvalid,
                           std::string(it->second.label) + "：该任务类型尚未开放批量触发");

    std::string bizDate;
    try {
        const auto& body = validate::jsonObject(req);
        bizDate = validate::requireString(body, "biz_date", 10, 10, "业务日期");
        if (!isDate10(bizDate))
            co_return failAuto(err::kBadRequest, "业务日期格式须为 YYYY-MM-DD");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }

    try {
        auto db = db::bankDb();
        // 日期合法性在入口 isDate10（含闰年）判定；此处仅比较是否晚于今天
        auto dv2 = co_await db->execSqlCoro(
            "SELECT (STR_TO_DATE(?, '%Y-%m-%d') <= CURDATE()) AS ok", bizDate);
        if (dv2[0]["ok"].as<int>() == 0)
            co_return failAuto(err::kBadRequest, "业务日期不得晚于今天");

        // 幂等注册：已有同类型同日期任务 → 按状态决定拒绝/重试
        int64_t jobId = 0;
        int retryCount = 0;
        // ⚠️ drogon::orm::Result 析构后 Row 引用失效（bad optional access，实测 FATAL）：
        // 存在性用独立 bool 记录，不在后续语句里再碰 exist
        bool isRetry = false;
        auto exist = co_await db->execSqlCoro(
            "SELECT job_id, status, retry_count FROM batch_job "
            "WHERE job_type = ? AND biz_date = ?",
            jobType, bizDate);
        isRetry = !exist.empty();
        if (isRetry) {
            const std::string st = exist[0]["status"].as<std::string>();
            retryCount = exist[0]["retry_count"].as<int>();
            if (st == "SUCCESS")
                co_return failAuto(err::kConflict,
                                   "该业务日期的任务已成功执行，不可重复触发（对象级幂等保障）");
            if (st == "RUNNING")
                co_return failAuto(err::kConflict, "该任务正在执行中，请勿重复触发");
            if (retryCount >= 3)
                co_return failAuto(err::kConflict, "重试次数已达上限（3 次），请人工排查失败明细");
            jobId = exist[0]["job_id"].as<int64_t>();
            auto up = co_await db->execSqlCoro(
                "UPDATE batch_job SET status = 'RUNNING', retry_count = retry_count + 1, "
                "started_at = NOW(3), finished_at = NULL "
                "WHERE job_id = ? AND status IN ('FAILED', 'PARTIAL')",
                jobId);
            if (up.affectedRows() != 1)
                co_return failAuto(err::kConflict, "任务状态已变化，请刷新后重试");
            // 重跑前清除上次 FAILED 明细（UK(job,object)；SUCCESS/SKIPPED 保留供追溯，
            // SP 幂等跳过已处理对象时会重新写 SKIPPED —— 先清同对象旧行避免撞 UK）
            co_await db->execSqlCoro(
                "DELETE FROM batch_job_log WHERE job_id = ?", jobId);
        } else {
            auto seq = co_await db->execSqlCoro("SELECT NEXT VALUE FOR seq_job AS n");
            const std::string jobNo = "JOB" + numbers::today8() + jobType.substr(0, 3) +
                                      numbers::lpad(seq[0]["n"].as<int64_t>(), 4);
            const std::string publicId = crypto::uuidV4();
            auto ins = co_await db->execSqlCoro(
                "INSERT INTO batch_job(public_id, job_no, job_type, biz_date, status, started_at) "
                "VALUES(?, ?, ?, ?, 'RUNNING', NOW(3))",
                publicId, jobNo, jobType, bizDate);
            (void)ins;
            auto idr = co_await db->execSqlCoro(
                "SELECT job_id FROM batch_job WHERE public_id = ?", publicId);
            jobId = idr[0]["job_id"].as<int64_t>();
        }

        // 调用存储过程（SP 内部逐对象独立事务 + batch_job_log 留痕）。
        // ⚠️ SP 不得返回结果集：CALL「结果集+OK」多响应致 Drogon mysql 连接
        // bad optional access FATAL（CP9 实测，sp_cleanup_idempotency 末尾 SELECT 已去掉）。
        const std::string sp = it->second.sp;
        if (jobType == "IDEM_CLEANUP")
            co_await db->execSqlCoro("CALL " + sp + "(?)", jobId);
        else
            co_await db->execSqlCoro("CALL " + sp + "(?, ?)", bizDate, jobId);

        // 汇总明细计数 → 任务终态
        auto agg = co_await db->execSqlCoro(
            "SELECT "
            "  SUM(result = 'SUCCESS') AS s, SUM(result = 'FAILED') AS f, "
            "  SUM(result = 'SKIPPED') AS k, COUNT(*) AS n "
            "FROM batch_job_log WHERE job_id = ?",
            jobId);
        const int succ = agg[0]["s"].isNull() ? 0 : agg[0]["s"].as<int>();
        const int fail = agg[0]["f"].isNull() ? 0 : agg[0]["f"].as<int>();
        const int skip = agg[0]["k"].isNull() ? 0 : agg[0]["k"].as<int>();
        const int total = agg[0]["n"].as<int>();
        const std::string finalStatus =
            fail > 0 ? (succ > 0 ? "PARTIAL" : "FAILED") : "SUCCESS";
        co_await db->execSqlCoro(
            "UPDATE batch_job SET status = ?, total_count = ?, success_count = ?, "
            "fail_count = ?, finished_at = NOW(3) WHERE job_id = ?",
            finalStatus, total, succ, fail, jobId);

        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "BATCH_RUN";
        e.objectType = "BATCH_JOB";
        auto pub = co_await db->execSqlCoro(
            "SELECT public_id FROM batch_job WHERE job_id = ?", jobId);
        e.objectId = pub[0]["public_id"].as<std::string>();
        e.afterValue = jobType + " " + bizDate + " " + finalStatus;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = fail > 0 ? "FAILED" : "SUCCESS";
        co_await audit::writeStandalone(e);

        Json::Value data;
        data["public_id"] = e.objectId;
        data["job_type"] = jobType;
        data["biz_date"] = bizDate;
        data["status"] = finalStatus;
        data["total_count"] = total;
        data["success_count"] = succ;
        data["fail_count"] = fail;
        data["skipped_count"] = skip;
        data["retry_count"] = retryCount + (isRetry ? 1 : 0);
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "batch run db error: " << e.base().what();
    }
    // 尽力把任务置 FAILED（C++20 禁止 catch handler 内 co_await，移到 handler 外；
    // 连接层异常时本语句也可能失败，忽略即可——RUNNING 残留下次触发会被拒绝并提示）
    try {
        co_await db::bankDb()->execSqlCoro(
            "UPDATE batch_job SET status = 'FAILED', finished_at = NOW(3) "
            "WHERE job_type = ? AND biz_date = ? AND status = 'RUNNING'",
            jobType, bizDate);
    } catch (...) {}
    co_return failAuto(err::kDbError, "批量任务执行异常，请在任务日志中查看明细后重试");
}

// =====================================================================
// 任务执行明细（分页 + result 筛选）
// =====================================================================
drogon::Task<HttpResponsePtr> jobLogs(const drogon::HttpRequestPtr& req,
                                      const std::string& jobPublicId)
{
    Paging pg;
    std::string result;
    try {
        pg = Paging::fromRequest(req);
        result = validate::queryEnum(req, "result",
                                     {"SUCCESS", "FAILED", "SKIPPED"}, "结果筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto job = co_await db->execSqlCoro(
            "SELECT job_id FROM batch_job WHERE public_id = ?", jobPublicId);
        if (job.empty())
            co_return failAuto(err::kNotFound, "任务不存在");
        const int64_t jobId = job[0]["job_id"].as<int64_t>();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM batch_job_log "
            "WHERE job_id = ? AND (result = ? OR ? = '')",
            jobId, result, result);
        auto rows = co_await db->execSqlCoro(
            "SELECT object_type, object_id, result, error_message, "
            "       DATE_FORMAT(created_at, '%Y-%m-%d %H:%i:%s') AS created_at "
            "FROM batch_job_log "
            "WHERE job_id = ? AND (result = ? OR ? = '') "
            "ORDER BY log_id LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            jobId, result, result);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["object_type"] = row["object_type"].as<std::string>();
            item["object_id"] = row["object_id"].as<std::string>();
            item["result"] = row["result"].as<std::string>();
            item["message"] = row["error_message"].isNull()
                                  ? "" : row["error_message"].as<std::string>();
            item["created_at"] = row["created_at"].as<std::string>();
            list.append(item);
        }
        co_return ok(Paging::envelope(list, c[0]["n"].as<int64_t>(), pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "batch logs db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::batch