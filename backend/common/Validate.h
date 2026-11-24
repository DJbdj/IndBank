#pragma once

// =====================================================================
// 参数校验助手（B3 公共底座）
// 控制器入口统一：try { ... } catch (const ValidationError& e) {
//     callback(bank::failAuto(bank::err::kBadRequest, e.what()));
// }
// 错误文案面向用户、可理解；不包含 SQL/表名/堆栈（AGENTS §6）。
// =====================================================================

#include <drogon/HttpRequest.h>
#include <json/json.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace bank::validate {

class ValidationError : public std::runtime_error
{
public:
    explicit ValidationError(const std::string& msg) : std::runtime_error(msg) {}
};

// 请求体必须是 JSON 对象
inline const Json::Value& jsonObject(const drogon::HttpRequestPtr& req)
{
    auto json = req->getJsonObject();
    if (!json || !json->isObject())
        throw ValidationError("请求体必须是合法的 JSON 对象");
    return *json;
}

inline std::string requireString(const Json::Value& obj,
                                 const char* key,
                                 size_t minLen,
                                 size_t maxLen,
                                 const char* label)
{
    const auto& v = obj[key];
    if (!v.isString())
        throw ValidationError(std::string(label) + "不能为空");
    const std::string s = v.asString();
    if (s.size() < minLen || s.size() > maxLen)
        throw ValidationError(std::string(label) + "长度须在 " +
                              std::to_string(minLen) + " 到 " +
                              std::to_string(maxLen) + " 个字符之间");
    return s;
}

inline std::string optionalString(const Json::Value& obj,
                                  const char* key,
                                  size_t maxLen,
                                  const char* label)
{
    const auto& v = obj[key];
    if (v.isNull()) return "";
    if (!v.isString())
        throw ValidationError(std::string(label) + "必须是字符串");
    const std::string s = v.asString();
    if (s.size() > maxLen)
        throw ValidationError(std::string(label) + "长度不能超过 " +
                              std::to_string(maxLen) + " 个字符");
    return s;
}

inline std::string requireEnum(const Json::Value& obj,
                               const char* key,
                               const std::vector<std::string>& allowed,
                               const char* label)
{
    const std::string s = requireString(obj, key, 1, 64, label);
    for (const auto& a : allowed)
        if (s == a) return s;
    throw ValidationError(std::string(label) + "取值不合法");
}

// 查询参数整数（page/size 等）：缺省用默认值；非法抛 ValidationError
inline int64_t queryInt(const drogon::HttpRequestPtr& req,
                        const std::string& key,
                        int64_t fallback,
                        int64_t minVal,
                        int64_t maxVal,
                        const char* label)
{
    const std::string raw = req->getParameter(key);
    if (raw.empty()) return fallback;
    int64_t v = 0;
    size_t i = 0;
    if (raw[0] == '-') throw ValidationError(std::string(label) + "必须是正整数");
    for (; i < raw.size(); ++i) {
        if (raw[i] < '0' || raw[i] > '9')
            throw ValidationError(std::string(label) + "必须是整数");
        v = v * 10 + (raw[i] - '0');
        if (v > maxVal) throw ValidationError(std::string(label) + "超出允许范围");
    }
    if (v < minVal)
        throw ValidationError(std::string(label) + "不能小于 " + std::to_string(minVal));
    return v;
}

// 可选枚举查询参数（筛选条件）：空串表示不过滤
inline std::string queryEnum(const drogon::HttpRequestPtr& req,
                             const std::string& key,
                             const std::vector<std::string>& allowed,
                             const char* label)
{
    const std::string raw = req->getParameter(key);
    if (raw.empty()) return "";
    for (const auto& a : allowed)
        if (raw == a) return raw;
    throw ValidationError(std::string(label) + "取值不合法");
}

}  // namespace bank::validate