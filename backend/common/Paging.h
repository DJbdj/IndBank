#pragma once

// =====================================================================
// 分页封装（B3 公共底座，接口清单 §1 / 需求 §10.4 / FR-SYS-03）
// 入参：page 默认 1；size 默认 20、最大 100（system_config page_size=20/100）
// 响应：data = { list, total, page, size }
// 用法：
//   auto pg = bank::Paging::fromRequest(req);
//   auto total = co_await db->execSqlCoro("SELECT COUNT(*) ... ", ...);
//   auto rows  = co_await db->execSqlCoro("SELECT ... LIMIT ? OFFSET ?",
//                                         ..., pg.size, pg.offset());
//   callback(bank::ok(bank::Paging::envelope(listJson, total, pg)));
// =====================================================================

#include <json/json.h>

#include <cstdint>
#include <string>

#include "common/Validate.h"

namespace bank {

struct Paging {
    static constexpr int64_t kDefaultSize = 20;
    static constexpr int64_t kMaxSize     = 100;

    int64_t page = 1;
    int64_t size = kDefaultSize;

    int64_t offset() const { return (page - 1) * size; }

    static Paging fromRequest(const drogon::HttpRequestPtr& req)
    {
        Paging pg;
        pg.page = validate::queryInt(req, "page", 1, 1, 1000000, "页码");
        pg.size = validate::queryInt(req, "size", kDefaultSize, 1, kMaxSize, "每页条数");
        return pg;
    }

    static Json::Value envelope(const Json::Value& list, int64_t total, const Paging& pg)
    {
        Json::Value data;
        data["list"]  = list;
        data["total"] = static_cast<Json::Int64>(total);
        data["page"]  = static_cast<Json::Int64>(pg.page);
        data["size"]  = static_cast<Json::Int64>(pg.size);
        return data;
    }
};

}  // namespace bank