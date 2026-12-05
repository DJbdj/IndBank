#include "services/ApprovalService.h"

#include "common/AddressRules.h"
#include "common/ApiResponse.h"
#include "common/Crypto.h"
#include "common/Decimal.h"
#include "common/Mask.h"
#include "common/Paging.h"
#include "common/Validate.h"
#include "db/DbUtil.h"
#include "services/AccountService.h"
#include "services/AuditService.h"
#include "services/AuthService.h"
#include "services/CreditCardService.h"

#include <sstream>

namespace bank::approval {

using drogon::HttpResponsePtr;
using drogon::orm::Transaction;

namespace {

drogon::Task<drogon::orm::Result> pendingApproval(
    const std::shared_ptr<Transaction>& tr, const std::string& publicId)
{
    co_return co_await tr->execSqlCoro(
        "SELECT approval_id, public_id, approval_no, biz_type, biz_id, apply_detail, "
        "       applicant_id, result "
        "FROM approval_record WHERE public_id = ? FOR UPDATE",
        publicId);
}

// hex → 二进制（实名变更密文承载）；非法返回空串
std::string fromHex(const std::string& h)
{
    if (h.size() % 2 != 0) return "";
    auto nib = [](char c, int& v) -> bool {
        if (c >= '0' && c <= '9') { v = c - '0'; return true; }
        if (c >= 'a' && c <= 'f') { v = c - 'a' + 10; return true; }
        if (c >= 'A' && c <= 'F') { v = c - 'A' + 10; return true; }
        return false;
    };
    std::string out;
    out.reserve(h.size() / 2);
    for (size_t i = 0; i < h.size(); i += 2) {
        int hi = 0, lo = 0;
        if (!nib(h[i], hi) || !nib(h[i + 1], lo)) return "";
        out.push_back(static_cast<char>((hi << 4) | lo));
    }
    return out;
}

}  // namespace

drogon::Task<HttpResponsePtr> list(const drogon::HttpRequestPtr& req)
{
    Paging pg;
    std::string bizType, result;
    try {
        pg = Paging::fromRequest(req);
        bizType = validate::queryEnum(req, "biz_type",
                                      {"ACCOUNT_OPEN", "UNLOSS", "UNFREEZE", "CLOSE_ACCOUNT",
                                       "CREDIT_CARD", "REAL_NAME_CHANGE", "WALLET_CHANGE"},
                                      "业务类型筛选");
        result = validate::queryEnum(req, "result",
                                     {"PENDING", "APPROVED", "REJECTED"}, "结果筛选");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto db = db::bankDb();
        auto c = co_await db->execSqlCoro(
            "SELECT COUNT(*) AS n FROM approval_record "
            "WHERE (biz_type = ? OR ? = '') AND (result = ? OR ? = '')",
            bizType, bizType, result, result);
        const int64_t total = c[0]["n"].as<int64_t>();
        auto rows = co_await db->execSqlCoro(
            "SELECT a.public_id, a.approval_no, a.biz_type, a.biz_id, a.result, a.reason, "
            "       a.apply_detail, u.username AS applicant_username, "
            "       DATE_FORMAT(a.applied_at, '%Y-%m-%d %H:%i:%s') AS applied_at, "
            "       DATE_FORMAT(a.reviewed_at, '%Y-%m-%d %H:%i:%s') AS reviewed_at "
            "FROM approval_record a LEFT JOIN `user` u ON u.user_id = a.applicant_id "
            "WHERE (a.biz_type = ? OR ? = '') AND (a.result = ? OR ? = '') "
            "ORDER BY a.applied_at DESC, a.approval_id DESC LIMIT " +
                std::to_string(pg.size) + " OFFSET " + std::to_string(pg.offset()),
            bizType, bizType, result, result);
        Json::Value list(Json::arrayValue);
        for (const auto& row : rows) {
            Json::Value item;
            item["public_id"] = row["public_id"].as<std::string>();
            item["approval_no"] = row["approval_no"].as<std::string>();
            item["biz_type"] = row["biz_type"].as<std::string>();
            item["result"] = row["result"].as<std::string>();
            item["reason"] = row["reason"].isNull() ? "" : row["reason"].as<std::string>();
            item["apply_detail"] = row["apply_detail"].isNull() ? "" : row["apply_detail"].as<std::string>();
            item["applicant_username"] = row["applicant_username"].isNull() ? "" : row["applicant_username"].as<std::string>();
            item["applied_at"] = row["applied_at"].as<std::string>();
            item["reviewed_at"] = row["reviewed_at"].isNull() ? Json::Value() : Json::Value(row["reviewed_at"].as<std::string>());
            list.append(item);
        }
        co_return ok(Paging::envelope(list, total, pg));
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "approval list db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> detail(const drogon::HttpRequestPtr& req,
                                     const std::string& publicId)
{
    try {
        auto db = db::bankDb();
        auto r = co_await db->execSqlCoro(
            "SELECT a.public_id, a.approval_no, a.biz_type, a.biz_id, a.result, a.reason, "
            "       a.apply_detail, a.applicant_id, u.username AS applicant_username, "
            "       DATE_FORMAT(a.applied_at, '%Y-%m-%d %H:%i:%s') AS applied_at, "
            "       DATE_FORMAT(a.reviewed_at, '%Y-%m-%d %H:%i:%s') AS reviewed_at "
            "FROM approval_record a LEFT JOIN `user` u ON u.user_id = a.applicant_id "
            "WHERE a.public_id = ?",
            publicId);
        if (r.empty())
            co_return failAuto(err::kNotFound, "审核记录不存在");
        const auto row = r[0];
        Json::Value data;
        data["public_id"] = row["public_id"].as<std::string>();
        data["approval_no"] = row["approval_no"].as<std::string>();
        data["biz_type"] = row["biz_type"].as<std::string>();
        data["result"] = row["result"].as<std::string>();
        data["reason"] = row["reason"].isNull() ? "" : row["reason"].as<std::string>();
        data["apply_detail"] = row["apply_detail"].isNull() ? "" : row["apply_detail"].as<std::string>();
        data["applicant_username"] = row["applicant_username"].isNull() ? "" : row["applicant_username"].as<std::string>();
        data["applied_at"] = row["applied_at"].as<std::string>();
        data["reviewed_at"] = row["reviewed_at"].isNull() ? Json::Value() : Json::Value(row["reviewed_at"].as<std::string>());
        const std::string bizType = row["biz_type"].as<std::string>();
        const int64_t bizId = row["biz_id"].as<int64_t>();
        if (bizType == "ACCOUNT_OPEN") {
            auto app = co_await db->execSqlCoro(
                "SELECT public_id, application_no, currency_code, status, reject_reason "
                "FROM account_application WHERE application_id = ?",
                bizId);
            if (!app.empty()) {
                Json::Value b;
                b["application_public_id"] = app[0]["public_id"].as<std::string>();
                b["application_no"] = app[0]["application_no"].as<std::string>();
                b["currency_code"] = app[0]["currency_code"].as<std::string>();
                b["application_status"] = app[0]["status"].as<std::string>();
                data["business"] = b;
            }
        } else if (bizType == "CREDIT_CARD") {
            auto app = co_await db->execSqlCoro(
                "SELECT a.public_id, a.application_no, a.status, a.approved_limit, "
                "       a.occupation, a.annual_income, p.product_name, p.card_level, "
                "       p.credit_limit_min, p.credit_limit_max "
                "FROM credit_card_application a "
                "JOIN card_product p ON p.product_id = a.card_product_id "
                "WHERE a.application_id = ?",
                bizId);
            if (!app.empty()) {
                Json::Value b;
                b["application_public_id"] = app[0]["public_id"].as<std::string>();
                b["application_no"] = app[0]["application_no"].as<std::string>();
                b["application_status"] = app[0]["status"].as<std::string>();
                b["product_name"] = app[0]["product_name"].as<std::string>();
                b["card_level"] = app[0]["card_level"].as<std::string>();
                b["occupation"] = app[0]["occupation"].as<std::string>();
                b["annual_income"] = app[0]["annual_income"].as<std::string>();
                b["credit_limit_min"] = app[0]["credit_limit_min"].as<std::string>();
                b["credit_limit_max"] = app[0]["credit_limit_max"].as<std::string>();
                b["approved_limit"] = app[0]["approved_limit"].isNull()
                                          ? Json::Value()
                                          : Json::Value(app[0]["approved_limit"].as<std::string>());
                data["business"] = b;
            }
        } else if (bizType == "WALLET_CHANGE") {
            // CP11：钱包添加/修改申请（biz_id=user_wallet_change.change_id）
            auto app = co_await db->execSqlCoro(
                "SELECT c.public_id, c.application_no, c.status, c.change_type, "
                "       a.asset_code, c.network, c.old_address, c.new_address, c.label "
                "FROM user_wallet_change c JOIN crypto_asset a ON a.asset_id = c.asset_id "
                "WHERE c.change_id = ?",
                bizId);
            if (!app.empty()) {
                Json::Value b;
                b["application_public_id"] = app[0]["public_id"].as<std::string>();
                b["application_no"] = app[0]["application_no"].as<std::string>();
                b["application_status"] = app[0]["status"].as<std::string>();
                b["change_type"] = app[0]["change_type"].as<std::string>();
                b["asset_code"] = app[0]["asset_code"].as<std::string>();
                b["network"] = app[0]["network"].as<std::string>();
                b["old_address"] = app[0]["old_address"].isNull() ? Json::Value()
                                       : Json::Value(app[0]["old_address"].as<std::string>());
                b["new_address"] = app[0]["new_address"].as<std::string>();
                b["label"] = app[0]["label"].isNull() ? Json::Value()
                                 : Json::Value(app[0]["label"].as<std::string>());
                data["business"] = b;
            }
        } else {
            auto acc = co_await db->execSqlCoro(
                "SELECT public_id, account_no, currency_code, status FROM bank_account "
                "WHERE account_id = ?",
                bizId);
            if (!acc.empty()) {
                Json::Value b;
                b["account_public_id"] = acc[0]["public_id"].as<std::string>();
                b["account_no"] = mask::cardNo(acc[0]["account_no"].as<std::string>());
                b["currency_code"] = acc[0]["currency_code"].as<std::string>();
                b["account_status"] = acc[0]["status"].as<std::string>();
                data["business"] = b;
            }
        }
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "approval detail db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

drogon::Task<HttpResponsePtr> approve(const drogon::HttpRequestPtr& req,
                                      const std::string& publicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string opinion, approvedLimit;
    try {
        const auto& body = validate::jsonObject(req);
        opinion = validate::optionalString(body, "reason", 255, "审核意见");
        // CREDIT_CARD 专用：审批额度（5000–50000，卡产品范围内复查在分支内）
        approvedLimit = validate::optionalString(body, "approved_limit", 20, "审批额度");
        if (!approvedLimit.empty() && !decimal::isPositiveAmount(approvedLimit))
            co_return failAuto(err::kAmountInvalid, "审批额度须为大于 0 的数字，最多两位小数");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto ar = co_await pendingApproval(tr, publicId);
        if (ar.empty())
            co_return failAuto(err::kNotFound, "审核记录不存在");
        const auto a = ar[0];
        if (a["result"].as<std::string>() != "PENDING")
            co_return failAuto(err::kConflict, "该申请已审核，重复审核被拒绝");
        const int64_t approvalId = a["approval_id"].as<int64_t>();
        const std::string bizType = a["biz_type"].as<std::string>();
        const int64_t bizId = a["biz_id"].as<int64_t>();

        if (bizType == "ACCOUNT_OPEN") {
            auto app = co_await tr->execSqlCoro(
                "SELECT application_id, user_id, currency_code, status "
                "FROM account_application WHERE application_id = ? FOR UPDATE",
                bizId);
            if (app.empty() || app[0]["status"].as<std::string>() != "PENDING")
                co_return failAuto(err::kConflict, "开户申请状态已变化");
            const int64_t userId = app[0]["user_id"].as<int64_t>();
            const std::string ccy = app[0]["currency_code"].as<std::string>();
            // M2 复查：审核通过时同用户同币种不得已有 ACTIVE 账户
            auto act = co_await tr->execSqlCoro(
                "SELECT account_id FROM bank_account "
                "WHERE user_id = ? AND currency_code = ? AND status = 'ACTIVE'",
                userId, ccy);
            if (!act.empty())
                co_return failAuto(err::kConflict, "该币种已有正常账户，无法通过开户");
            co_await account::createAccountWithCard(tr, userId, ccy);
            co_await tr->execSqlCoro(
                "UPDATE account_application SET status = 'APPROVED', reviewed_by = ?, "
                "reviewed_at = NOW(3) WHERE application_id = ?",
                operatorId, bizId);
        } else if (bizType == "UNLOSS" || bizType == "UNFREEZE") {
            auto acc = co_await tr->execSqlCoro(
                "SELECT status FROM bank_account WHERE account_id = ? FOR UPDATE", bizId);
            if (acc.empty())
                co_return failAuto(err::kNotFound, "账户不存在");
            const std::string from = bizType == "UNLOSS" ? "LOST" : "FROZEN";
            if (acc[0]["status"].as<std::string>() != from)
                co_return failAuto(err::kStatusInvalid, "账户状态已变化，无法通过");
            co_await account::changeStatus(tr, bizId, from, "ACTIVE",
                                           bizType == "UNLOSS" ? "解挂审核通过" : "解冻审核通过",
                                           approvalId, operatorId, true);
        } else if (bizType == "CLOSE_ACCOUNT") {
            const std::string block = co_await account::closeBlockReason(tr, bizId);
            if (!block.empty())
                co_return failAuto(err::kStatusInvalid, block);
            co_await account::changeStatus(tr, bizId, "ACTIVE", "CLOSED", "销户审核通过",
                                           approvalId, operatorId, true);
        } else if (bizType == "REAL_NAME_CHANGE") {
            Json::Value detail;
            Json::CharReaderBuilder rb;
            std::string errs;
            const std::string raw = a["apply_detail"].isNull() ? "" : a["apply_detail"].as<std::string>();
            std::istringstream ss(raw);
            if (!Json::parseFromStream(rb, ss, &detail, &errs))
                co_return failAuto(err::kInternalError, "申请数据损坏");
            const std::string newName = detail["new_real_name"].asString();
            const std::string cipher = fromHex(detail["new_id_card_cipher"].asString());
            const std::string bidx = detail["new_id_card_bidx"].asString();
            if (newName.empty() || cipher.empty() || bidx.empty())
                co_return failAuto(err::kInternalError, "申请数据不完整");
            auto dup = co_await tr->execSqlCoro(
                "SELECT user_id FROM `user` WHERE id_card_bidx = ? AND user_id <> ?",
                bidx, a["applicant_id"].as<int64_t>());
            if (!dup.empty())
                co_return failAuto(err::kConflict, "该身份证号已被其他账号使用");
            co_await tr->execSqlCoro(
                "UPDATE `user` SET real_name = ?, id_card_cipher = ?, id_card_bidx = ? "
                "WHERE user_id = ?",
                newName, cipher, bidx, a["applicant_id"].as<int64_t>());
        } else if (bizType == "CREDIT_CARD") {
            // 信用卡申请通过：审批额度必填且在卡产品范围与 5000–50000 内（BR-CARD-01）
            if (approvedLimit.empty())
                co_return failAuto(err::kBadRequest, "信用卡审核通过须指定审批额度 approved_limit");
            auto app = co_await tr->execSqlCoro(
                "SELECT a.application_id, a.user_id, a.status, "
                "       p.credit_limit_min, p.credit_limit_max "
                "FROM credit_card_application a "
                "JOIN card_product p ON p.product_id = a.card_product_id "
                "WHERE a.application_id = ? FOR UPDATE",
                bizId);
            if (app.empty() || app[0]["status"].as<std::string>() != "PENDING")
                co_return failAuto(err::kConflict, "信用卡申请状态已变化");
            auto lim = co_await tr->execSqlCoro(
                "SELECT (CAST(? AS DECIMAL(18,2)) BETWEEN 5000 AND 50000) AS global_ok, "
                "       (CAST(? AS DECIMAL(18,2)) BETWEEN CAST(? AS DECIMAL(18,2)) "
                "        AND CAST(? AS DECIMAL(18,2))) AS product_ok",
                approvedLimit, approvedLimit,
                app[0]["credit_limit_min"].as<std::string>(),
                app[0]["credit_limit_max"].as<std::string>());
            if (lim[0]["global_ok"].as<int>() == 0)
                co_return failAuto(err::kBadRequest, "审批额度须在 5000–50000 元之间（BR-CARD-01）");
            if (lim[0]["product_ok"].as<int>() == 0)
                co_return failAuto(err::kBadRequest,
                                   "审批额度须在卡产品范围 " +
                                       app[0]["credit_limit_min"].as<std::string>() + "–" +
                                       app[0]["credit_limit_max"].as<std::string>() + " 元内");
            co_await tr->execSqlCoro(
                "UPDATE credit_card_application SET approved_limit = CAST(? AS DECIMAL(18,2)) "
                "WHERE application_id = ?",
                approvedLimit, bizId);
            // M3 复查 + 建卡（DB uk_user_active 生成列唯一键兜底）
            co_await credit::createCardForApplication(tr, bizId, operatorId);
        } else if (bizType == "WALLET_CHANGE") {
            // CP11：钱包添加/修改审核通过 → 创建钱包 / 变更地址（同事务）
            auto cr = co_await tr->execSqlCoro(
                "SELECT c.change_id, c.user_id, c.wallet_id, c.change_type, c.asset_id, "
                "       c.network, c.new_address, c.label, c.status, a.asset_code "
                "FROM user_wallet_change c JOIN crypto_asset a ON a.asset_id = c.asset_id "
                "WHERE c.change_id = ? FOR UPDATE",
                bizId);
            if (cr.empty() || cr[0]["status"].as<std::string>() != "PENDING")
                co_return failAuto(err::kConflict, "钱包申请状态已变化");
            // Result 跨 co_await 先拷贝（Drogon 实测坑）
            const std::string changeType = cr[0]["change_type"].as<std::string>();
            const int64_t applicantId = cr[0]["user_id"].as<int64_t>();
            const int64_t assetId = cr[0]["asset_id"].as<int64_t>();
            const std::string network = cr[0]["network"].as<std::string>();
            const std::string newAddress = cr[0]["new_address"].as<std::string>();
            const std::string newLabel = cr[0]["label"].isNull() ? "" : cr[0]["label"].as<std::string>();
            const std::string assetCode = cr[0]["asset_code"].as<std::string>();
            const bool hasWallet = !cr[0]["wallet_id"].isNull();
            const int64_t walletId = hasWallet ? cr[0]["wallet_id"].as<int64_t>() : 0;
            // 地址格式复查（字典 format；提交时已校验，审核时再验防字典变更）
            auto nf = co_await tr->execSqlCoro(
                "SELECT address_format FROM crypto_network "
                "WHERE asset_id = ? AND network_code = ? AND status = 'ACTIVE'",
                assetId, network);
            if (nf.empty())
                co_return failAuto(err::kStatusInvalid, "交易链已停用或不存在，无法通过");
            if (!address::addressValidForFormat(nf[0]["address_format"].as<std::string>(),
                                                newAddress))
                co_return failAuto(err::kBadRequest, "地址格式与交易链不匹配（BR-CR-05）");
            if (changeType == "MODIFY") {
                auto w = co_await tr->execSqlCoro(
                    "SELECT wallet_id, user_id, status FROM user_wallet_address "
                    "WHERE wallet_id = ? FOR UPDATE",
                    walletId);
                if (w.empty() || w[0]["user_id"].as<int64_t>() != applicantId)
                    co_return failAuto(err::kConflict, "钱包不存在或归属已变化");
                if (w[0]["status"].as<std::string>() != "ACTIVE")
                    co_return failAuto(err::kStatusInvalid, "钱包已停用，无法通过修改");
                co_await tr->execSqlCoro(
                    "UPDATE user_wallet_address SET address = ?, label = ? WHERE wallet_id = ?",
                    newAddress,
                    newLabel.empty() ? std::optional<std::string>{}
                                     : std::optional<std::string>{newLabel},
                    walletId);
            } else {
                // ADD：M2 式复查——同用户同资产同链不得已有钱包
                auto dup = co_await tr->execSqlCoro(
                    "SELECT wallet_id FROM user_wallet_address "
                    "WHERE user_id = ? AND asset_id = ? AND network = ?",
                    applicantId, assetId, network);
                if (!dup.empty())
                    co_return failAuto(err::kConflict, "该资产此链已有钱包，无法通过添加");
                auto ins = co_await tr->execSqlCoro(
                    "INSERT INTO user_wallet_address "
                    "(public_id, user_id, asset_id, network, address, label, status) "
                    "VALUES (?, ?, ?, ?, ?, ?, 'ACTIVE')",
                    crypto::uuidV4(), applicantId, assetId, network, newAddress,
                    newLabel.empty() ? std::optional<std::string>{}
                                     : std::optional<std::string>{newLabel});
                const int64_t newWalletId = static_cast<int64_t>(ins.insertId());
                co_await tr->execSqlCoro(
                    "UPDATE user_wallet_change SET wallet_id = ? WHERE change_id = ?",
                    newWalletId, bizId);
            }
            co_await tr->execSqlCoro(
                "UPDATE user_wallet_change SET status = 'APPROVED', reviewed_by = ?, "
                "reviewed_at = NOW(3) WHERE change_id = ?",
                operatorId, bizId);
            (void)assetCode;
        } else {
            co_return failAuto(err::kStatusInvalid, "该业务类型尚未开放审核");
        }

        co_await tr->execSqlCoro(
            "UPDATE approval_record SET result = 'APPROVED', reason = ?, approver_id = ?, "
            "reviewed_at = NOW(3) WHERE approval_id = ?",
            opinion.empty() ? std::optional<std::string>{} : std::optional<std::string>{opinion},
            operatorId, approvalId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "APPROVAL_APPROVE";
        e.objectType = "APPROVAL";
        e.objectId = publicId;
        e.afterValue = bizType;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["result"] = "APPROVED";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "approval approve db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
    catch (const std::runtime_error& e) {
        co_return failAuto(err::kStatusInvalid, e.what());
    }
}

drogon::Task<HttpResponsePtr> reject(const drogon::HttpRequestPtr& req,
                                     const std::string& publicId)
{
    const int64_t operatorId = req->attributes()->get<int64_t>("userId");
    const std::string requestId = req->attributes()->get<std::string>("requestId");
    std::string reason;
    try {
        const auto& body = validate::jsonObject(req);
        reason = validate::requireString(body, "reason", 1, 255, "驳回理由");
    }
    catch (const validate::ValidationError& e) {
        co_return failAuto(err::kBadRequest, e.what());
    }
    try {
        auto tr = co_await db::bankDb()->newTransactionCoro();
        auto ar = co_await pendingApproval(tr, publicId);
        if (ar.empty())
            co_return failAuto(err::kNotFound, "审核记录不存在");
        const auto a = ar[0];
        if (a["result"].as<std::string>() != "PENDING")
            co_return failAuto(err::kConflict, "该申请已审核，重复审核被拒绝");
        const int64_t approvalId = a["approval_id"].as<int64_t>();
        const std::string bizType = a["biz_type"].as<std::string>();
        if (bizType == "ACCOUNT_OPEN") {
            co_await tr->execSqlCoro(
                "UPDATE account_application SET status = 'REJECTED', reject_reason = ?, "
                "reviewed_by = ?, reviewed_at = NOW(3) "
                "WHERE application_id = ? AND status = 'PENDING'",
                reason, operatorId, a["biz_id"].as<int64_t>());
        } else if (bizType == "CREDIT_CARD") {
            co_await tr->execSqlCoro(
                "UPDATE credit_card_application SET status = 'REJECTED', reject_reason = ?, "
                "reviewed_by = ?, reviewed_at = NOW(3) "
                "WHERE application_id = ? AND status = 'PENDING'",
                reason, operatorId, a["biz_id"].as<int64_t>());
        } else if (bizType == "WALLET_CHANGE") {
            co_await tr->execSqlCoro(
                "UPDATE user_wallet_change SET status = 'REJECTED', reject_reason = ?, "
                "reviewed_by = ?, reviewed_at = NOW(3) "
                "WHERE change_id = ? AND status = 'PENDING'",
                reason, operatorId, a["biz_id"].as<int64_t>());
        }
        co_await tr->execSqlCoro(
            "UPDATE approval_record SET result = 'REJECTED', reason = ?, approver_id = ?, "
            "reviewed_at = NOW(3) WHERE approval_id = ?",
            reason, operatorId, approvalId);
        audit::Entry e;
        e.operatorId = operatorId;
        e.operatorRole = "ADMIN";
        e.actionType = "APPROVAL_REJECT";
        e.objectType = "APPROVAL";
        e.objectId = publicId;
        e.afterValue = reason;
        e.requestId = requestId;
        e.ipAddress = auth::clientIp(req);
        e.result = "SUCCESS";
        co_await audit::write(tr, e);
        const bool committed = co_await db::commit(std::move(tr));
        if (!committed) co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
        Json::Value data;
        data["result"] = "REJECTED";
        co_return ok(data);
    }
    catch (const drogon::orm::DrogonDbException& e) {
        LOG_ERROR << "approval reject db error: " << e.base().what();
        co_return failAuto(err::kDbError, "服务暂时不可用，请稍后重试");
    }
}

}  // namespace bank::approval