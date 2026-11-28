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
// 接口清单 §1：UTF-8，中文不做 Unicode 转义 —— jsoncpp 默认会把中文
// 转成 \uXXXX，必须用 emitUTF8=true 的 StreamWriterBuilder 自行序列化。
// =====================================================================

inline std::string dumpJsonUtf8(const Json::Value& value)
{
    Json::StreamWriterBuilder builder;
    builder["emitUTF8"]    = true;
    builder["indentation"] = "";
    return Json::writeString(builder, value);
}

// CP10 回归修复（实践记录第 32 条）：CP9 曾在此显式 addHeader("Content-Length")，
// 但 Drogon 的 makeHeaderString 对任何带 body 的普通响应都会按 bodyPtr_->length()
// 自动写一份 content-length，再把 headers_ map 里的手动头追加一份 → 每个响应
// 恒带两份 Content-Length。curl/浏览器宽容放行（电池全绿漏检），Node llhttp
//（Vite 代理）严格拒收 → Parse Error → 502，前端登录全断。
// 源码核实（drogon 1.9.13 HttpResponseImpl.cc）：chunked 路径仅限 streamCallback，
// 普通 setBody 响应恒走 Content-Length —— CP9「>1KB 无 AE 挂起」实为 WSL Clash
// 代理劫持 localhost 的叠加假象（实践记录第 27 条），显式头补丁系误诊。
// 规约：响应体一律只走 setBody，长度交给框架计算；禁止手动设置 Content-Length。
inline void setJsonBody(const drogon::HttpResponsePtr& resp, const std::string& body)
{
    resp->setBody(body);
}

inline drogon::HttpResponsePtr ok(const Json::Value& data = Json::Value())
{
    Json::Value body;
    body["code"]    = 0;
    body["message"] = "success";
    body["data"]    = data;

    auto resp = drogon::HttpResponse::newHttpResponse();
    resp->setStatusCode(drogon::k200OK);
    resp->setContentTypeCode(drogon::CT_APPLICATION_JSON);
    setJsonBody(resp, dumpJsonUtf8(body));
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

    auto resp = drogon::HttpResponse::newHttpResponse();
    resp->setStatusCode(httpStatus);
    resp->setContentTypeCode(drogon::CT_APPLICATION_JSON);
    setJsonBody(resp, dumpJsonUtf8(body));
    return resp;
}

// ---------------------------------------------------------------------
// 错误码表（B3 已补全，与 docs/接口清单.md §2 同步维护）
//
// kForbidden 对应组件验收表第 7 项"后端同时验证角色权限和数据归属"；
// kConflict  对应第 4 项"资金接口使用幂等键"。
// ---------------------------------------------------------------------
namespace err {

constexpr int kBadRequest          = 40001;  // 参数不合法 / 校验失败
constexpr int kUnauthorized        = 40101;  // 未登录或会话过期（含凭据错误/锁定）
constexpr int kForbidden           = 40301;  // 无权访问该数据（角色或数据归属校验失败）
constexpr int kNotFound            = 40401;  // 资源不存在
constexpr int kConflict            = 40901;  // 重复提交 / 幂等键冲突 / 状态不允许
constexpr int kInternalError       = 50000;  // 未分类的服务端异常
constexpr int kDbError             = 50001;  // 数据库异常（对外不暴露任何细节）
// ---- 设计扩展码（接口清单 §2，B6 资金引擎起大量使用）----
constexpr int kAmountInvalid       = 40002;  // 金额精度/范围非法
constexpr int kLimitExceeded       = 40003;  // 超单笔/日累计限额
constexpr int kBalanceInsufficient = 40004;  // 余额/可用额度不足
constexpr int kQuoteExpired        = 40005;  // 报价过期/行情过期
constexpr int kTradePwdError       = 40006;  // 交易密码错误
constexpr int kStatusInvalid       = 40902;  // 非法状态迁移
constexpr int kTooManyRequests     = 42901;  // 频率超限（报告 8.1.4 预留扩展码，B4 登记）

}  // namespace err

// 业务码 → HTTP 状态码（接口清单 §1：HTTP 状态码同步语义）
inline drogon::HttpStatusCode httpStatusFor(int code)
{
    switch (code) {
        case err::kBadRequest:
        case err::kAmountInvalid:
        case err::kLimitExceeded:
        case err::kBalanceInsufficient:
        case err::kQuoteExpired:
        case err::kTradePwdError:
            return drogon::k400BadRequest;
        case err::kUnauthorized:   return drogon::k401Unauthorized;
        case err::kForbidden:      return drogon::k403Forbidden;
        case err::kNotFound:       return drogon::k404NotFound;
        case err::kConflict:
        case err::kStatusInvalid:  return drogon::k409Conflict;
        case err::kTooManyRequests: return drogon::k429TooManyRequests;
        default:                   return drogon::k500InternalServerError;
    }
}

// 按错误码自动映射 HTTP 状态码的 fail（B3 起业务代码统一用它）
inline drogon::HttpResponsePtr failAuto(int code, const std::string& message)
{
    return fail(code, message, httpStatusFor(code));
}

}  // namespace bank
