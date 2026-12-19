#include <drogon/drogon.h>

#include "services/AccountService.h"

/**
 * 借记卡（接口清单 §3.3，B5）。
 * GET  /cards             本人卡列表（脱敏）
 * POST /cards/{id}/reveal 验证交易密码后查看完整卡号与关联账号（写审计）
 * POST /cards/{id}/loss   挂失（即时生效，账户+卡联动 LOST，BR-ACC-03）
 * POST /cards/{id}/unloss 解挂申请（走审核，BR-ACC-02/03）
 */
class CardController : public drogon::HttpController<CardController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(CardController::list, "/api/v1/cards", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CardController::reveal, "/api/v1/cards/{id}/reveal", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(CardController::loss, "/api/v1/cards/{id}/loss", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(CardController::unloss, "/api/v1/cards/{id}/unloss", drogon::Post, "AuthFilter");
    METHOD_LIST_END

    drogon::Task<> list(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> reveal(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback,
                          std::string id);
    drogon::Task<> loss(const drogon::HttpRequestPtr req,
                        std::function<void(const drogon::HttpResponsePtr&)> callback,
                        std::string id);
    drogon::Task<> unloss(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback,
                          std::string id);
};

drogon::Task<> CardController::list(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::account::listCards(req));
    co_return;
}

drogon::Task<> CardController::reveal(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::revealCard(req, id));
    co_return;
}

drogon::Task<> CardController::loss(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::lossCard(req, id));
    co_return;
}

drogon::Task<> CardController::unloss(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::account::applyUnloss(req, id));
    co_return;
}