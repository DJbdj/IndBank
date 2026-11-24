#pragma once

// =====================================================================
// 审计日志服务（audit_log，BR-GEN-07 / 报告 8.6，D8：服务层事务内写入）
// 只写不改：本服务不提供任何 UPDATE/DELETE 路径。
// 内容不含密码/令牌/完整卡号/完整证件号（调用方负责脱敏后传入）。
// =====================================================================

#include <drogon/drogon.h>

#include <cstdint>
#include <memory>
#include <string>

namespace bank::audit {

struct Entry {
    int64_t operatorId = 0;          // 0 → NULL（系统任务）
    std::string operatorRole;        // USER / ADMIN / SYSTEM
    std::string actionType;          // LOGIN / LOGOUT / LOGIN_LOCKED / FORBIDDEN ...
    std::string objectType;          // SESSION / USER / ACCOUNT ...
    std::string objectId;            // 对外 public_id 或业务编号
    std::string beforeValue;         // 业务字段或脱敏值
    std::string afterValue;
    std::string requestId;           // UUID（§10.2 日志追踪）
    std::string ipAddress;
    std::string result;              // SUCCESS / FAILED
};

// 事务内写入（与业务写操作同事务：业务回滚则审计一并回滚，
// 用于「成功留痕」；安全事件类失败审计用 writeStandalone 独立落库）
drogon::Task<> write(const std::shared_ptr<drogon::orm::Transaction>& tr,
                     const Entry& e);

// 独立事务写入（失败登录/越权等安全事件：即使业务失败也必须留痕）
drogon::Task<> writeStandalone(const Entry& e);

}  // namespace bank::audit