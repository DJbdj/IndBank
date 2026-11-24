#include "services/IdempotencyService.h"

#include "common/Validate.h"
#include "services/ConfigService.h"

namespace bank::idem {

namespace {

// UUID 形态校验（8-4-4-4-12 hex；CHAR(36) 严格匹配，超长会被 MariaDB 拒绝）
bool isUuid(const std::string& s)
{
    if (s.size() != 36) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return false;
        } else {
            const char c = s[i];
            const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
                             (c >= 'A' && c <= 'F');
            if (!hex) return false;
        }
    }
    return true;
}

}  // namespace

drogon::Task<CheckResult> check(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId,
    const std::string& apiPath,
    const std::string& key,
    const std::string& digest)
{
    if (!isUuid(key))
        throw validate::ValidationError("Idempotency-Key 必须是 UUID 格式");

    CheckResult out;
    auto r = co_await tr->execSqlCoro(
        "SELECT idem_id, request_digest, response_body, "
        "       (expires_at <= NOW(3)) AS is_expired "
        "FROM idempotency_key "
        "WHERE user_id = ? AND api_path = ? AND idem_key = ? FOR UPDATE",
        userId, apiPath, key);

    if (!r.empty()) {
        const auto& row = r[0];
        if (row["is_expired"].as<bool>()) {
            // 24h 过期：物理清理是「不物理删除」原则的明示例外（D10）
            co_await tr->execSqlCoro(
                "DELETE FROM idempotency_key WHERE idem_id = ?",
                row["idem_id"].as<int64_t>());
        } else {
            out.idemId = row["idem_id"].as<int64_t>();
            if (row["request_digest"].as<std::string>() != digest) {
                out.kind = CheckKind::Conflict;
                co_return out;
            }
            if (row["response_body"].isNull()) {
                out.kind = CheckKind::InProgress;
                co_return out;
            }
            out.kind = CheckKind::Replay;
            out.cachedBody = row["response_body"].as<std::string>();
            co_return out;
        }
    }

    const int ttlHours = co_await ConfigService::instance().getInt("idempotency_ttl", 24);
    auto ins = co_await tr->execSqlCoro(
        "INSERT INTO idempotency_key "
        "(user_id, api_path, idem_key, request_digest, expires_at) "
        "VALUES (?, ?, ?, ?, DATE_ADD(NOW(3), INTERVAL ? HOUR))",
        userId, apiPath, key, digest, ttlHours);
    out.kind = CheckKind::Fresh;
    out.idemId = static_cast<int64_t>(ins.insertId());
    co_return out;
}

drogon::Task<> storeResult(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t idemId,
    const std::string& responseBodyJson)
{
    co_await tr->execSqlCoro(
        "UPDATE idempotency_key SET response_body = ? WHERE idem_id = ?",
        responseBodyJson, idemId);
    co_return;
}

}  // namespace bank::idem