#pragma once

// =====================================================================
// 幂等键服务（idempotency_key 表，BR-GEN-04 / D9 / 接口清单 §1）
// 语义：按「用户 + 接口 + 键」唯一；
//   同键同内容 → 返回首次执行结果（Replay）
//   同键不同内容 → 40901（Conflict）
//   首次执行尚未完成 → 40901（InProgress，防并发双花）
//   键已过 24h → 物理删除旧记录后按新请求处理（D10 明示例外）
// 用法（B6 资金接口）：在业务事务【内】先 check（FOR UPDATE 持锁到提交），
// 业务成功后 storeResult 写回首响应，再 commit。
// =====================================================================

#include <drogon/drogon.h>

#include <cstdint>
#include <memory>
#include <string>

namespace bank::idem {

enum class CheckKind { Fresh, Replay, Conflict, InProgress };

struct CheckResult {
    CheckKind kind = CheckKind::Fresh;
    int64_t idemId = 0;            // Fresh 时为新记录 id，供 storeResult
    std::string cachedBody;        // Replay 时为首次响应的 data JSON 串
};

// key 必须是 UUID（DI-16，CHAR(36)）；digest 为请求体规范化 JSON 的 SHA-256。
// 非法 key 抛 validate::ValidationError（40001）。
drogon::Task<CheckResult> check(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t userId,
    const std::string& apiPath,
    const std::string& key,
    const std::string& digest);

drogon::Task<> storeResult(
    const std::shared_ptr<drogon::orm::Transaction>& tr,
    int64_t idemId,
    const std::string& responseBodyJson);

}  // namespace bank::idem