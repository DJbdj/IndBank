#include <drogon/drogon.h>

#include "common/ApiResponse.h"
#include "common/Mask.h"

/**
 * 个人资料（接口清单 §3.2，B3 只实现 GET；PUT 在 B4）。
 * GET /api/v1/profile —— 本人资料（脱敏），兼作前端刷新后的会话恢复探针。
 * 数据归属：user_id 一律取自会话属性（报告 8.1 第 3 道）。
 */
class ProfileController : public drogon::HttpController<ProfileController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(ProfileController::getProfile, "/api/v1/profile", drogon::Get, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> getProfile(const drogon::HttpRequestPtr req,
                              std::function<void(const drogon::HttpResponsePtr&)> callback);
};

drogon::Task<> ProfileController::getProfile(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    const int64_t userId = req->attributes()->get<int64_t>("userId");
    try {
        auto db = drogon::app().getDbClient("bank");
        auto r = co_await db->execSqlCoro(
            "SELECT u.public_id, u.username, u.real_name, u.phone, u.status, "
            "       u.must_change_password, "
            "       DATE_FORMAT(u.last_login_at, '%Y-%m-%d %H:%i:%s') AS last_login_at, "
            "       p.email, p.address, p.occupation "
            "FROM `user` u LEFT JOIN user_profile p ON p.user_id = u.user_id "
            "WHERE u.user_id = ?",
            userId);
        if (r.empty()) {
            callback(bank::failAuto(bank::err::kForbidden, "无权访问该数据"));
            co_return;
        }
        const auto row = r[0];
        Json::Value data;
        data["public_id"]            = row["public_id"].as<std::string>();
        data["username"]             = row["username"].as<std::string>();
        data["real_name"]            = bank::mask::name(row["real_name"].as<std::string>());
        data["phone"]                = bank::mask::phone(row["phone"].as<std::string>());
        data["status"]               = row["status"].as<std::string>();
        data["must_change_password"] = row["must_change_password"].as<bool>();
        data["last_login_at"]        = row["last_login_at"].isNull()
                                           ? Json::Value() : Json::Value(row["last_login_at"].as<std::string>());
        data["email"]      = row["email"].isNull() ? "" : row["email"].as<std::string>();
        data["address"]    = row["address"].isNull() ? "" : row["address"].as<std::string>();
        data["occupation"] = row["occupation"].isNull() ? "" : row["occupation"].as<std::string>();
        data["role"]       = req->attributes()->get<std::string>("roleCode");
        callback(bank::ok(data));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "profile db error: " << e.base().what();
        callback(bank::failAuto(bank::err::kDbError, "服务暂时不可用，请稍后重试"));
    }
    co_return;
}