#include "services/AuditService.h"

#include "db/DbUtil.h"

namespace bank::audit {

namespace {

drogon::Task<> insert(const drogon::orm::DbClientPtr& client, const Entry& e)
{
    // operator_id = 0 → NULL（系统批量任务）；空串字段落 NULL 保持语义干净
    co_await client->execSqlCoro(
        "INSERT INTO audit_log "
        "(operator_id, operator_role, action_type, object_type, object_id, "
        " before_value, after_value, request_id, ip_address, result) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
        e.operatorId == 0 ? std::optional<int64_t>{} : std::optional<int64_t>{e.operatorId},
        e.operatorRole.empty() ? std::optional<std::string>{} : std::optional<std::string>{e.operatorRole},
        e.actionType,
        e.objectType,
        e.objectId.empty() ? std::optional<std::string>{} : std::optional<std::string>{e.objectId},
        e.beforeValue.empty() ? std::optional<std::string>{} : std::optional<std::string>{e.beforeValue},
        e.afterValue.empty() ? std::optional<std::string>{} : std::optional<std::string>{e.afterValue},
        e.requestId.empty() ? std::optional<std::string>{} : std::optional<std::string>{e.requestId},
        e.ipAddress.empty() ? std::optional<std::string>{} : std::optional<std::string>{e.ipAddress},
        e.result);
    co_return;
}

}  // namespace

drogon::Task<> write(const std::shared_ptr<drogon::orm::Transaction>& tr,
                     const Entry& e)
{
    co_await insert(tr, e);
}

drogon::Task<> writeStandalone(const Entry& e)
{
    auto tr = co_await db::bankDb()->newTransactionCoro();
    co_await insert(tr, e);
    const bool ok = co_await db::commit(std::move(tr));
    if (!ok)
        LOG_ERROR << "audit commit failed: action=" << e.actionType
                  << " object=" << e.objectType;
}

}  // namespace bank::audit