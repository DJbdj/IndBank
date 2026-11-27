#pragma once

// =====================================================================
// 业务日批处理框架（CP2 杠杆组件，C1 存款/C2 理财/C3 账单共用）
//   GET  /admin/batch-jobs               任务列表（类型/状态筛选，分页）
//   POST /admin/batch-jobs/{type}/run    管理员指定业务日期触发
//   GET  /admin/batch-jobs/{id}/logs     单任务执行明细（分页）
// 防重复执行（13.1 / 表 7-11）：
//   batch_job UK(job_type, biz_date)：同类型同业务日期只允许一个任务；
//   SUCCESS 后再触发 → 40901；FAILED/PARTIAL → retry_count+1（≤3）重跑，
//   SP 内部按对象幂等（interest_record.biz_key / bill UK / income UK），
//   已处理对象 SKIPPED —— 「指定日期可重复验证」由此成立。
// =====================================================================

#include <drogon/drogon.h>

namespace bank::batch {

drogon::Task<drogon::HttpResponsePtr> listJobs(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> runJob(const drogon::HttpRequestPtr& req,
                                             const std::string& jobType);
drogon::Task<drogon::HttpResponsePtr> jobLogs(const drogon::HttpRequestPtr& req,
                                              const std::string& jobPublicId);

}  // namespace bank::batch