#!/usr/bin/env python3
"""精修 dbml2sql 初稿 → IndBank/database/schema.sql（设计阶段工具，不入库）。

事实源：docs/design/schema.dbml（外键 Ref、索引 indexes 块均从 DBML 重新解析生成，
不使用 dbml2sql 的 FK 输出——其 1:1 Ref 方向不可靠；表级 COMMENT 复用初稿 ALTER 行）。
注入：ENGINE/CHARSET/COLLATE、created_at/updated_at 默认值、CHECK 约束（需求 7.4）。
追加：schema_append.sql（视图/触发器/存储过程）。
"""
import os
import re
import sys

_HERE = os.path.dirname(os.path.abspath(__file__))            # database/tools/
_REPO = os.path.dirname(os.path.dirname(_HERE))               # 仓库根
DRAFT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(_REPO, "..", ".scratch", "schema-draft-mysql.sql")
DBML = sys.argv[2] if len(sys.argv) > 2 else os.path.join(_REPO, "docs", "design", "schema.dbml")
APPEND = sys.argv[3] if len(sys.argv) > 3 else os.path.join(_HERE, "schema_append.sql")
OUT = sys.argv[4] if len(sys.argv) > 4 else os.path.join(_REPO, "database", "schema.sql")

draft = open(DRAFT, encoding="utf-8").read()
dbml = open(DBML, encoding="utf-8").read()
append_sql = open(APPEND, encoding="utf-8").read()

# ---- 1. CREATE TABLE 块（保持初稿顺序 = DBML 域顺序） ----
tables = re.findall(r"CREATE TABLE `(\w+)` \((.*?)\n\);", draft, re.S)
assert len(tables) == 59, f"expect 59 tables, got {len(tables)}"

# ---- 2. 表级 COMMENT ----
tcomments = dict(re.findall(r"ALTER TABLE `(\w+)` COMMENT = '([^']*)';", draft))

# ---- 3. DBML 解析：indexes 块 + Ref ----
dbml_tables = re.findall(r"^Table (\w+) \{(.*?)^\}", dbml, re.S | re.M)
indexes_by_table = {}
for tname, tbody in dbml_tables:
    m = re.search(r"indexes \{(.*?)\}", tbody, re.S)
    if not m:
        continue
    entries = []
    for line in m.group(1).strip().splitlines():
        line = line.strip()
        if not line or line.startswith("//"):
            continue
        opts = ""
        mo = re.match(r"\(([^)]+)\)\s*\[(.*)\]$", line)
        if mo:
            cols, opts = mo.group(1), mo.group(2)
        else:
            mo = re.match(r"\(([^)]+)\)$", line)
            if mo:
                cols = mo.group(1)
            else:
                mo = re.match(r"(\w+)\s*\[(.*)\]$", line)
                if mo:
                    cols, opts = mo.group(1), mo.group(2)
                else:
                    mo = re.match(r"(\w+)$", line)
                    if mo:
                        cols = mo.group(1)
                    else:
                        raise ValueError(f"unparsed index line in {tname}: {line!r}")
        collist = [c.strip() for c in cols.split(",")]
        is_unique = "unique" in opts
        mn = re.search(r"name:\s*'([^']+)'", opts)
        name = mn.group(1) if mn else (("uk_" if is_unique else "idx_") + tname + "_" + "_".join(collist))
        entries.append((name, is_unique, collist))
    indexes_by_table[tname] = entries

refs, seen = [], set()
for m in re.finditer(r"^Ref:\s*(\w+)\.(\w+)\s*(>|<|-)\s*(\w+)\.(\w+)", dbml, re.M):
    lt, lc, sym, rt, rc = m.groups()
    child, ccol, parent, pcol = (rt, rc, lt, lc) if sym == "<" else (lt, lc, rt, rc)
    key = (child, ccol, parent, pcol)
    if key not in seen:
        seen.add(key)
        refs.append(key)
assert len(refs) == 103, f"expect 103 refs, got {len(refs)}"

# ---- 4. CHECK 约束（需求 7.4：金额>0、余额>=0、状态枚举、日期关系、标记列） ----
CHECKS = {
    "user": ["status IN ('ACTIVE','DISABLED','LOCKED')"],
    "role": ["status IN ('ACTIVE','DISABLED')"],
    "security_credential": ["credential_type IN ('LOGIN','TRADE')", "fail_count >= 0"],
    "user_session": ["endpoint IN ('USER','ADMIN')"],
    "login_log": ["result IN ('SUCCESS','FAILED')", "login_type IN ('USER','ADMIN')"],
    "audit_log": ["result IN ('SUCCESS','FAILED')"],
    "currency": ["decimal_places BETWEEN 0 AND 4"],
    "bank_account": [
        "balance >= 0", "frozen_amount >= 0", "frozen_amount <= balance",
        "status IN ('ACTIVE','FROZEN','LOST','CLOSED')",
        "default_marker IS NULL OR default_marker = 1",
    ],
    "bank_card": ["status IN ('ACTIVE','LOST','FROZEN','CLOSED')"],
    "account_application": [
        "status IN ('PENDING','APPROVED','REJECTED','CANCELLED')",
    ],
    "user_limit": [
        "per_txn_limit > 0", "daily_limit > 0", "daily_limit >= per_txn_limit", "used_amount >= 0",
    ],
    "limit_config": [
        "per_txn_default > 0", "per_txn_max >= per_txn_default",
        "daily_default >= per_txn_default", "daily_max >= daily_default",
    ],
    "transaction": [
        "amount > 0",
        "status IN ('PENDING','SUCCESS','FAILED','REVERSED')",
        "(txn_type NOT IN ('CARD_PAY','CARD_REPAY') OR card_id IS NOT NULL)",
        "(txn_type NOT IN ('PAYMENT','CARD_PAY') OR merchant_id IS NOT NULL)",
    ],
    "account_flow": ["amount > 0", "direction IN ('DEBIT','CREDIT')"],
    "merchant": ["status IN ('ACTIVE','DISABLED')"],
    "idempotency_key": ["expires_at > created_at"],
    "deposit_product": [
        "term_months IN (3,6,12,24,36)", "annual_rate > 0", "min_amount > 0",
        "currency_code = 'CNY'", "status IN ('ACTIVE','DISABLED')",
    ],
    "deposit_contract": [
        "principal > 0", "maturity_date >= start_date", "annual_rate_snapshot > 0",
        "status IN ('ACTIVE','MATURED','EARLY_WITHDRAWN','CLOSED')",
    ],
    "interest_record": [
        "interest_amount > 0", "days >= 0", "period_end >= period_start",
        "interest_type IN ('DEPOSIT_MATURITY','DEPOSIT_EARLY','DEMAND_QUARTERLY')",
        "status IN ('PENDING','POSTED','FAILED')",
    ],
    "wealth_product": [
        "term_days > 0", "annual_yield > 0", "min_amount > 0",
        "risk_level IN ('R1','R2','R3')", "status IN ('ON_SALE','OFF_SALE')",
    ],
    "wealth_order": [
        "amount > 0", "maturity_date >= start_date",
        "status IN ('PENDING','CONFIRMED','MATURED','REDEEMED','REDEEMED_EARLY','CANCELLED')",
    ],
    "wealth_position": ["principal > 0", "status IN ('HOLDING','SETTLED')"],
    "wealth_income": ["amount > 0", "status IN ('ACCRUED','PAID')"],
    "fund": ["status IN ('ACTIVE','DISABLED')"],
    "fund_nav": ["unit_nav > 0"],
    "fund_order": [
        "direction IN ('SUBSCRIBE','REDEEM')", "nav_snapshot > 0", "units >= 0",
        "status IN ('PENDING','CONFIRMED','REDEEMED','CANCELLED')",
    ],
    "fund_position": ["units >= 0", "avg_cost >= 0", "status IN ('HOLDING','CLOSED')"],
    "card_product": [
        "credit_limit_min > 0", "credit_limit_max >= credit_limit_min",
        "status IN ('ACTIVE','DISABLED')",
    ],
    "credit_card_application": [
        "status IN ('PENDING','APPROVED','REJECTED','CANCELLED')",
        "approved_limit IS NULL OR (approved_limit BETWEEN 5000 AND 50000)",
        "annual_income >= 0",
    ],
    "credit_card": [
        "total_limit BETWEEN 5000 AND 50000", "used_limit >= 0",
        "status IN ('ACTIVE','FROZEN','CLOSED')",
        "bill_day BETWEEN 1 AND 28", "due_day BETWEEN 1 AND 28",
    ],
    "credit_card_bill": [
        "bill_amount >= 0", "paid_amount >= 0", "unpaid_amount >= 0",
        "period_end >= period_start", "due_date >= period_end",
        "status IN ('UNPAID','PARTIALLY_PAID','PAID','OVERDUE')",
    ],
    "bill_item": ["amount > 0"],
    "repayment": ["amount > 0", "status IN ('SUCCESS','FAILED')"],
    "market_data_source": ["source_type IN ('FX','CRYPTO')", "status IN ('ACTIVE','DISABLED')"],
    "fx_rate_batch": [
        "quote_unit > 0", "source_type IN ('auto_boc','manual')",
        "status IN ('draft','active','superseded')",
    ],
    "fx_rate_item": [
        "spot_buy IS NULL OR spot_buy > 0", "spot_sell IS NULL OR spot_sell > 0",
        "norm_spot_buy IS NULL OR norm_spot_buy > 0",
        "norm_spot_sell IS NULL OR norm_spot_sell > 0",
        "norm_conversion IS NULL OR norm_conversion > 0",
    ],
    "fx_quote": [
        "from_amount > 0", "to_amount_estimated > 0", "rate > 0",
        "direction IN ('BUY_FOREX','SELL_FOREX')", "rate_type IN ('SPOT_SELL','SPOT_BUY')",
        "status IN ('ACTIVE','USED','EXPIRED')", "expires_at > created_at",
    ],
    "fx_order": [
        "from_amount > 0", "to_amount > 0", "rate_snapshot > 0",
        "rounding_diff >= 0", "cny_equivalent > 0",
        "status IN ('SUCCESS','FAILED')", "from_account_id <> to_account_id",
    ],
    "crypto_asset": ["display_decimals BETWEEN 1 AND 18"],
    "crypto_price": ["price > 0", "quote_currency IN ('USD','USDT','CNY')"],
    "crypto_position": ["quantity >= 0", "avg_cost >= 0"],
    "crypto_order": [
        "quantity > 0", "price_snapshot > 0", "cny_amount > 0",
        "direction IN ('BUY','SELL')", "status IN ('SUCCESS','FAILED')",
    ],
    "demo_wallet_address": ["status IN ('ACTIVE','DISABLED')"],
    "crypto_network": ["status IN ('ACTIVE','DISABLED')", "address_format IN ('BTC_BASE58_BECH32','EVM_HEX')"],
    "user_wallet_address": ["status IN ('ACTIVE','DISABLED')"],
    "user_wallet_change": ["status IN ('PENDING','APPROVED','REJECTED')", "change_type IN ('ADD','MODIFY')"],
    "crypto_kline": ["interval_minutes IN (1,5,60,1440)", "high >= low AND open > 0 AND close > 0", "quote_currency IN ('USD','USDT','CNY')"],
    "approval_record": ["result IN ('PENDING','APPROVED','REJECTED')"],
    "batch_job": [
        "total_count >= 0", "success_count >= 0", "fail_count >= 0",
        "retry_count BETWEEN 0 AND 3", "status IN ('RUNNING','SUCCESS','FAILED','PARTIAL')",
    ],
    "batch_job_log": ["result IN ('SUCCESS','FAILED','SKIPPED')"],
    "workday_calendar": ["cal_year BETWEEN 2000 AND 2100"],
}

# ---- 4b. STORED 生成列（M3：marker 由 status 自动派生，DB 级同步唯一性，免应用维护） ----
# default_marker 是用户选择、不可由 status 派生，仍应用维护，不在此列。
GENERATED = {
    ("bank_account", "active_marker"): "IF(`status` = 'ACTIVE', 1, NULL)",
    ("account_application", "pending_marker"): "IF(`status` = 'PENDING', 1, NULL)",
    ("credit_card_application", "pending_marker"): "IF(`status` = 'PENDING', 1, NULL)",
    ("credit_card", "active_marker"): "IF(`status` = 'ACTIVE', 1, NULL)",
    ("user_wallet_change", "pending_wallet_marker"): "IF(`status` = 'PENDING' AND `change_type` = 'MODIFY', `wallet_id`, NULL)",
    ("user_wallet_change", "pending_add_marker"): "IF(`status` = 'PENDING' AND `change_type` = 'ADD', CONCAT(`user_id`, ':', `asset_id`, ':', `network`), NULL)",
}

GENERATED_COMMENTS = {
    ("user_wallet_change", "pending_wallet_marker"): "D1/M3：在途修改唯一（每钱包至多一条）",
    ("user_wallet_change", "pending_add_marker"): "D1/M3：在途添加唯一（每人每资产每链至多一条）",
}

HEADER = """-- =====================================================================
-- IndBank 网上银行系统 · 数据库创建脚本（DDL）
-- 库名 indbank · MariaDB 11.8 (InnoDB, utf8mb4/utf8mb4_unicode_ci)
--
-- 事实源：docs/design/schema.dbml（59 实体，需求 V1.2 §7.1 + CP11 扩展 4 表）
-- 生成方式：dbml2sql(@dbml/cli) 导出初稿 → database/tools/refine_schema.py 精修
--   （外键/索引自 DBML 重新解析生成；注入 CHECK/表选项/时间戳默认值；
--     追加视图/触发器/存储过程段）。修改表结构请先改 DBML 再重新生成。
--
-- 执行（root，LF 换行必须——.gitattributes 已强制 *.sql eol=lf）：
--   bash scripts/wsl/db-reset.sh          # 全量重建
--   sudo mariadb < database/schema.sql    # 单独执行
-- 应用账号 bank_app 仅有 SELECT/INSERT/UPDATE/DELETE/EXECUTE/SHOW VIEW。
-- =====================================================================

CREATE DATABASE IF NOT EXISTS `indbank` CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;
USE `indbank`;
SET NAMES utf8mb4;
"""

out = [HEADER]
n_idx = n_chk = 0
for tname, body in tables:
    lines = []
    for ln in body.rstrip().split("\n"):
        ln = re.sub(r"(`created_at` datetime\(3\) NOT NULL)(?!\s*DEFAULT)",
                    r"\1 DEFAULT CURRENT_TIMESTAMP(3)", ln)
        ln = re.sub(r"(`updated_at` datetime\(3\) NOT NULL)(?!\s*DEFAULT)",
                    r"\1 DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3)", ln)
        mg = re.match(r"\s*`(\w+)` (\w+(?:\(\d+(?:,\d+)?\))?)(.*)$", ln)
        if mg and (tname, mg.group(1)) in GENERATED:
            col, typ = mg.group(1), mg.group(2)
            comma = "," if ln.rstrip().endswith(",") else ""
            gen_cmt = GENERATED_COMMENTS.get((tname, col),
                'D1/M3：STORED 生成列，由 status 自动派生，DB 级同步唯一性')
            ln = (f"  `{col}` {typ} AS ({GENERATED[(tname, col)]}) STORED "
                  f"COMMENT '{gen_cmt}'{comma}")
        lines.append(ln)
    block = "\n".join(lines).rstrip()

    extras = []
    for name, uniq, cols in indexes_by_table.get(tname, []):
        colstr = ", ".join(f"`{c}`" for c in cols)
        extras.append(f"  UNIQUE KEY `{name}` ({colstr})" if uniq else f"  KEY `{name}` ({colstr})")
        n_idx += 1
    for i, chk in enumerate(CHECKS.get(tname, []), 1):
        extras.append(f"  CONSTRAINT `chk_{tname}_{i}` CHECK ({chk})")
        n_chk += 1
    if extras:
        block += ",\n" + ",\n".join(extras)

    tail = ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci"
    cmt = tcomments.get(tname)
    if cmt:
        assert "'" not in cmt, f"comment quote in {tname}"
        tail += f" COMMENT='{cmt}'"
    out.append(f"CREATE TABLE `{tname}` (\n{block}\n{tail};\n")

out.append("\n-- ---------- 外键（自 DBML Ref 生成；1:1 引用按 DBML 书写方向子表在左） ----------\n")
for child, ccol, parent, pcol in refs:
    out.append(f"ALTER TABLE `{child}` ADD CONSTRAINT `fk_{child}_{ccol}` "
               f"FOREIGN KEY (`{ccol}`) REFERENCES `{parent}` (`{pcol}`);")

# ---- 5b. 复合外键（CP11：DBML Ref 仅单列，复合 FK 在此登记生成） ----
COMPOSITE_FKS = [
    ("crypto_order", "fk_crypto_order_network", ["asset_id", "network"],
     "crypto_network", ["asset_id", "network_code"]),
    ("user_wallet_address", "fk_user_wallet_address_network", ["asset_id", "network"],
     "crypto_network", ["asset_id", "network_code"]),
]
for child, name, ccols, parent, pcols in COMPOSITE_FKS:
    cs = ", ".join(f"`{c}`" for c in ccols)
    ps = ", ".join(f"`{c}`" for c in pcols)
    out.append(f"ALTER TABLE `{child}` ADD CONSTRAINT `{name}` "
               f"FOREIGN KEY ({cs}) REFERENCES `{parent}` ({ps});")

out.append("\n" + append_sql)

text = "\n".join(out)
with open(OUT, "w", encoding="utf-8", newline="\n") as fp:
    fp.write(text)

print(f"OK tables=59 fks={len(refs)} indexes={n_idx} checks={n_chk} "
      f"lines={text.count(chr(10))} bytes={len(text.encode('utf-8'))}")
