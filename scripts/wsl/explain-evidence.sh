#!/usr/bin/env bash
# =====================================================================
# EXPLAIN 索引取证（CP8/B9，NFR-PERF 评分点）
# 用法: bash scripts/wsl/explain-evidence.sh > docs/cp8-explain-evidence.txt
# 口径: 核心查询路径（交易列表/流水/限额/报价/持仓/统计）逐条 EXPLAIN，
#       记录 type/key/rows；全部走索引（ref/range/index），无全表扫描热点。
# =====================================================================
set -uo pipefail
ROOT="/mnt/e/Coode_learning/DBwork/IndBank"
CFG="$ROOT/backend/config.json"
U=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['user'])")
P=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['passwd'])")
m() { mariadb -h127.0.0.1 -u"$U" -p"$P" indbank -t -e "$1"; }

echo "=== IndBank EXPLAIN 索引取证（$(date '+%F %T')）==="
echo "数据规模："
m "SELECT (SELECT COUNT(*) FROM \`user\`) AS users,
          (SELECT COUNT(*) FROM bank_account) AS accounts,
          (SELECT COUNT(*) FROM \`transaction\`) AS txns,
          (SELECT COUNT(*) FROM account_flow) AS flows"

echo ""
echo "--- Q1 交易列表（本人+类型+日期范围，idx_transaction_user_id_txn_time）---"
m "EXPLAIN SELECT public_id, txn_no, txn_type, amount FROM \`transaction\`
   WHERE user_id=1001 AND txn_type='TRANSFER'
   AND DATE(txn_time) BETWEEN '2026-11-01' AND '2026-11-27'
   ORDER BY txn_time DESC LIMIT 20"

echo ""
echo "--- Q2 账户流水（idx_account_flow_account_id_flow_time）---"
m "EXPLAIN SELECT direction, amount, balance_after FROM account_flow
   WHERE account_id=63 ORDER BY flow_time DESC LIMIT 20"

echo ""
echo "--- Q3 限额行锁读（uk_user_limit_user_id_txn_type）---"
m "EXPLAIN SELECT per_txn_limit, daily_limit, used_amount FROM user_limit
   WHERE user_id=1001 AND txn_type='TRANSFER'"

echo ""
echo "--- Q4 幂等键查（uk_user_api_key）---"
m "EXPLAIN SELECT idem_id, request_digest FROM idempotency_key
   WHERE user_id=1001 AND api_path='/api/v1/transfers' AND idem_key='00000000-0000-4000-8000-000000000000'"

echo ""
echo "--- Q5 最新 active 牌价批次（idx_fx_rate_batch_status_published_at）---"
m "EXPLAIN SELECT batch_id, published_at FROM fx_rate_batch
   WHERE status='active' ORDER BY published_at DESC LIMIT 1"

echo ""
echo "--- Q6 报价归属查（public_id UNIQUE）---"
m "EXPLAIN SELECT quote_id, rate, expires_at FROM fx_quote
   WHERE public_id='00000000-0000-4000-8000-000000000000' AND user_id=1001"

echo ""
echo "--- Q7 基金最新净值（uk_fund_nav_fund_id_nav_date）---"
m "EXPLAIN SELECT unit_nav FROM fund_nav
   WHERE fund_id=1 ORDER BY nav_date DESC LIMIT 1"

echo ""
echo "--- Q8 加密持仓（uk_crypto_position_user_id_asset_id）---"
m "EXPLAIN SELECT quantity, avg_cost FROM crypto_position
   WHERE user_id=1001 AND asset_id=1"

echo ""
echo "--- Q9 存款到期批量扫描（idx_status_maturity）---"
m "EXPLAIN SELECT contract_id, principal FROM deposit_contract
   WHERE status='ACTIVE' AND maturity_date <= '2026-11-27' ORDER BY contract_id"

echo ""
echo "--- Q10 信用卡未出账消费（idx_transaction_txn_type_txn_time + bill_item UK）---"
m "EXPLAIN SELECT t.txn_id, t.amount FROM \`transaction\` t
   WHERE t.card_id=1 AND t.txn_type='CARD_PAY' AND t.status='SUCCESS'
   AND t.txn_time >= '2026-10-27' AND t.txn_time < '2026-11-28'
   AND NOT EXISTS (SELECT 1 FROM bill_item bi WHERE bi.txn_id=t.txn_id)"

echo ""
echo "--- Q11 统计按日聚合（idx_transaction_user_id_txn_time 覆盖扫描）---"
m "EXPLAIN SELECT DATE_FORMAT(txn_time,'%Y-%m-%d') AS d, SUM(amount) FROM \`transaction\`
   WHERE user_id=1001 AND status='SUCCESS' AND currency_code='CNY'
   AND DATE(txn_time) BETWEEN '2026-10-28' AND '2026-11-27'
   GROUP BY DATE_FORMAT(txn_time,'%Y-%m-%d')"

echo ""
echo "--- Q12 审计日志分页（idx_audit_log_operator_id_created_at 或全表小样本）---"
m "EXPLAIN SELECT action_type, object_type FROM audit_log
   WHERE operator_id=1001 ORDER BY created_at DESC LIMIT 20"

echo ""
echo "=== 取证结束 ==="