#include <drogon/drogon.h>

#include "services/CryptoService.h"

/**
 * 加密货币（接口清单 §3.11 / §3.13，CP7/C5）。
 * GET  /crypto/prices       行情（30min TTL）
 * POST /crypto/orders       模拟买卖（幂等●）
 * GET  /crypto/positions    持仓
 * GET  /crypto/orders       订单
 * GET  /crypto/wallets      演示钱包（非充值入口）
 * 管理端：/admin/crypto/assets、/admin/crypto/prices、/admin/wallets
 */
class CryptoController : public drogon::HttpController<CryptoController>
{
public:
    METHOD_LIST_BEGIN
    ADD_METHOD_TO(CryptoController::prices, "/api/v1/crypto/prices", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CryptoController::order, "/api/v1/crypto/orders", drogon::Post, "AuthFilter");
    ADD_METHOD_TO(CryptoController::positions, "/api/v1/crypto/positions", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CryptoController::orders, "/api/v1/crypto/orders", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CryptoController::wallets, "/api/v1/crypto/wallets", drogon::Get, "AuthFilter");
    ADD_METHOD_TO(CryptoController::adminAssets, "/api/v1/admin/crypto/assets", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(CryptoController::updateAsset, "/api/v1/admin/crypto/assets/{code}", drogon::Put, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(CryptoController::publishPrice, "/api/v1/admin/crypto/prices", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(CryptoController::adminWallets, "/api/v1/admin/wallets", drogon::Get, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(CryptoController::createWallet, "/api/v1/admin/wallets", drogon::Post, "AuthFilter", "AdminFilter");
    ADD_METHOD_TO(CryptoController::updateWallet, "/api/v1/admin/wallets/{id}", drogon::Put, "AuthFilter", "AdminFilter");
    METHOD_LIST_END

    drogon::Task<> prices(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> order(const drogon::HttpRequestPtr req,
                         std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> positions(const drogon::HttpRequestPtr req,
                             std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> orders(const drogon::HttpRequestPtr req,
                          std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> wallets(const drogon::HttpRequestPtr req,
                           std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminAssets(const drogon::HttpRequestPtr req,
                               std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateAsset(const drogon::HttpRequestPtr req,
                               std::function<void(const drogon::HttpResponsePtr&)> callback,
                               std::string code);
    drogon::Task<> publishPrice(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> adminWallets(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> createWallet(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback);
    drogon::Task<> updateWallet(const drogon::HttpRequestPtr req,
                                std::function<void(const drogon::HttpResponsePtr&)> callback,
                                std::string id);
};

drogon::Task<> CryptoController::prices(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::prices(req));
    co_return;
}

drogon::Task<> CryptoController::order(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::order(req));
    co_return;
}

drogon::Task<> CryptoController::positions(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::positions(req));
    co_return;
}

drogon::Task<> CryptoController::orders(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::listOrders(req));
    co_return;
}

drogon::Task<> CryptoController::wallets(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::wallets(req));
    co_return;
}

drogon::Task<> CryptoController::adminAssets(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::adminAssets(req));
    co_return;
}

drogon::Task<> CryptoController::updateAsset(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string code)
{
    callback(co_await bank::cryptoasset::updateAsset(req, code));
    co_return;
}

drogon::Task<> CryptoController::publishPrice(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::publishPrice(req));
    co_return;
}

drogon::Task<> CryptoController::adminWallets(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::adminWallets(req));
    co_return;
}

drogon::Task<> CryptoController::createWallet(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback)
{
    callback(co_await bank::cryptoasset::createWallet(req));
    co_return;
}

drogon::Task<> CryptoController::updateWallet(
    const drogon::HttpRequestPtr req,
    std::function<void(const drogon::HttpResponsePtr&)> callback,
    std::string id)
{
    callback(co_await bank::cryptoasset::updateWallet(req, id));
    co_return;
}