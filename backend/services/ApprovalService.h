#pragma once

// =====================================================================
// 通用审核中心服务（B5，approval_record；开户/解挂/解冻/销户/实名变更共用）
// 申请:审核=1:1（uk_biz）；重复审核拒绝（40901）；驳回必填理由；
// 通过时按 biz_type 分发业务动作（同事务）；审核期间业务对象保持原状态。
// =====================================================================

#include <drogon/drogon.h>

#include <string>

namespace bank::approval {

drogon::Task<drogon::HttpResponsePtr> list(const drogon::HttpRequestPtr& req);
drogon::Task<drogon::HttpResponsePtr> detail(const drogon::HttpRequestPtr& req,
                                             const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> approve(const drogon::HttpRequestPtr& req,
                                              const std::string& publicId);
drogon::Task<drogon::HttpResponsePtr> reject(const drogon::HttpRequestPtr& req,
                                             const std::string& publicId);

}  // namespace bank::approval