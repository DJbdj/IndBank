#pragma once

#include <drogon/HttpResponse.h>
#include <json/json.h>

#include <string>

namespace bank {

// =====================================================================
// 统一响应体：{ code, message, data }
//   code == 0  表示成功
//   code != 0  为业务错误码（5 位，见 docs/接口清单.md）
// 前端 frontend/src/services/http.ts 的 unwrap() 与此严格对应。
// =====================================================================

inline drogon::HttpResponsePtr ok(const Json::Value& data = Json::Value())
{
    Json::Value body;
    body["code"]    = 0;
    body["message"] = "success";
    body["data"]    = data;

    auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
    resp->setStatusCode(drogon::k200OK);
    return resp;
}

inline drogon::HttpResponsePtr fail(int code,
                                    const std::string& message,
                                    drogon::HttpStatusCode httpStatus = drogon::k200OK)
{
    Json::Value body;
    body["code"]    = code;
    body["message"] = message;
    body["data"]    = Json::nullValue;

    auto resp = drogon::HttpResponse::newHttpJsonResponse(body);
    resp->setStatusCode(httpStatus);
    return resp;
}

// ---------------------------------------------------------------------
// 错误码表（B3 公共底座会补全，并同步到 docs/接口清单.md）
//
// kForbidden 对应组件验收表第 7 项"后端同时验证角色权限和数据归属"；
// kConflict  对应第 4 项"资金接口使用幂等键"。
// 现在看着用不上，但它们是两个验收项在后端的唯一落点，先占位。
// ---------------------------------------------------------------------
namespace err {

constexpr int kBadRequest     = 40001;  // 参数不合法 / 校验失败
constexpr int kUnauthorized   = 40101;  // 未登录或会话过期
constexpr int kForbidden      = 40301;  // 无权访问该数据（数据归属校验失败）
constexpr int kNotFound       = 40401;  // 资源不存在
constexpr int kConflict       = 40901;  // 重复提交 / 幂等键冲突 / 状态不允许
constexpr int kInternalError  = 50000;  // 未分类的服务端异常
constexpr int kDbError        = 50001;  // 数据库异常（对外不暴露任何细节）

}  // namespace err

}  // namespace bank
