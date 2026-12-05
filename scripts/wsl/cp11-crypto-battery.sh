#!/usr/bin/env bash
# =====================================================================
# CP11 加密货币扩展专项电池（WSL Kali 内执行）
# 用法: bash scripts/wsl/cp11-crypto-battery.sh
# 前置: 迁移 cp11-crypto.sql 已执行；后端运行中（CP11 二进制）
# 覆盖: 链字典/选链买卖/价差 realized/用户钱包审核闭环/K线/涨跌
# 可重跑: 钱包 MODIFY 两地址按轮次交替；K线夹具固定桶 upsert 幂等
# =====================================================================
set -uo pipefail
API=http://127.0.0.1:8080/api/v1
ROOT="/mnt/e/Coode_learning/DBwork/IndBank"
CFG="$ROOT/backend/config.json"
U=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['user'])")
P=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['passwd'])")
m() { mariadb -h127.0.0.1 -u"$U" -p"$P" indbank -N -B -e "$1" 2>/dev/null; }
JAR=/tmp/cp11-jar.txt; AJAR=/tmp/cp11-admin-jar.txt
PASS=0; FAIL=0
ok()   { PASS=$((PASS+1)); echo "PASS  $1"; }
bad()  { FAIL=$((FAIL+1)); echo "FAIL  $1  (期望 $2, 实际 $3)"; }
assert_code() {
  local got; got=$(echo "$3" | python3 -c "import sys,json;print(json.load(sys.stdin)['code'])" 2>/dev/null || echo PARSE_ERR)
  if [ "$got" = "$2" ]; then ok "$1"; else bad "$1" "$2" "$got"; fi
}
uuid() { python3 -c "import uuid;print(uuid.uuid4())"; }
post() { curl -s --noproxy "*" -m 20 -b "$JAR" -c "$JAR" -H 'Content-Type: application/json' ${3:+-H "Idempotency-Key: $3"} -X POST "$API$1" -d "$2"; }
put()  { curl -s --noproxy "*" -m 20 -b "$JAR" -c "$JAR" -H 'Content-Type: application/json' -X PUT "$API$1" -d "$2"; }
get()  { curl -s --noproxy "*" -m 20 -b "$JAR" -c "$JAR" "$API$1"; }
aget() { curl -s --noproxy "*" -m 20 -b "$AJAR" "$API$1"; }
apost() { curl -s --noproxy "*" -m 30 -b "$AJAR" -H 'Content-Type: application/json' -X POST "$API$1" -d "$2"; }

echo "=== 0. 登录 ==="
rm -f "$JAR" "$AJAR"
R=$(post /auth/login '{"username":"test_u000001","password":"Demo@12345"}')
assert_code "用户登录" 0 "$R"
RA=$(curl -s --noproxy "*" -m 20 -c "$AJAR" -H 'Content-Type: application/json' -X POST "$API/admin/auth/login" -d '{"username":"admin","password":"Admin@CP12345"}')
assert_code "管理员登录" 0 "$RA"
ACC=$(get '/accounts?page=1&size=100' | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(a['public_id'] for a in d if a['currency_code']=='CNY' and a['status']=='ACTIVE'))")

echo "=== 1. 链字典 ==="
R=$(get '/crypto/networks?asset_code=BTC')
assert_code "链字典查询" 0 "$R"
HAS_BTC=$(echo "$R" | python3 -c "import sys,json;print(any(n['network_code']=='Bitcoin' for n in json.load(sys.stdin)['data']['list']))")
[ "$HAS_BTC" = "True" ] && ok "BTC 含 Bitcoin 链" || bad "BTC 链" True "$HAS_BTC"

echo "=== 2. 选链买卖 ==="
# 确保有有效行情（管理员发布）
apost /admin/crypto/prices '{"asset_code":"BTC","usd_price":"61471.00"}' >/dev/null
apost /admin/crypto/prices '{"asset_code":"ETH","usd_price":"1724.28"}' >/dev/null
# 日累计夹具复位（同日多轮）
m "UPDATE user_limit SET used_amount=0, used_date=CURDATE() WHERE user_id=(SELECT user_id FROM \`user\` WHERE username='test_u000001') AND txn_type='CRYPTO_BUY'"
R=$(post /crypto/orders '{"asset_code":"BTC","account_id":"'$ACC'","network":"Bitcoin","direction":"BUY","amount":"5000.00","trade_password":"135790"}' "$(uuid)")
assert_code "BTC 选链买入" 0 "$R"
NET=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['network'])" 2>/dev/null)
[ "$NET" = "Bitcoin" ] && ok "订单回传 network=Bitcoin" || bad "订单 network" Bitcoin "$NET"
# 错链：BTC + Ethereum
R=$(post /crypto/orders '{"asset_code":"BTC","account_id":"'$ACC'","network":"Ethereum","direction":"BUY","amount":"100.00","trade_password":"135790"}' "$(uuid)")
assert_code "错链 BTC+Ethereum 40001" 40001 "$R"
# 缺 network
R=$(post /crypto/orders '{"asset_code":"BTC","account_id":"'$ACC'","direction":"BUY","amount":"100.00","trade_password":"135790"}' "$(uuid)")
assert_code "缺 network 40001" 40001 "$R"
# 订单列表含 network
R=$(get '/crypto/orders?page=1&size=5')
HAS_NET=$(echo "$R" | python3 -c "import sys,json;print(all('network' in o for o in json.load(sys.stdin)['data']['list']))")
[ "$HAS_NET" = "True" ] && ok "订单列表含 network 字段" || bad "订单列表 network" True "$HAS_NET"

echo "=== 3. 价差卖出钉死 realized_income ==="
# 买@P1 已成交（5000）；发布 P2≠P1 → 卖半 → realized = ROUND(HALF×P2,2) − ROUND(HALF×avg_cost,2) ≠ 0
QTY=$(get '/crypto/positions?page=1&size=20&status=HOLDING' | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(p['quantity'] for p in d if p['asset_code']=='BTC'))")
AVG=$(get '/crypto/positions?page=1&size=20&status=HOLDING' | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(p['avg_cost'] for p in d if p['asset_code']=='BTC'))")
apost /admin/crypto/prices '{"asset_code":"BTC","usd_price":"62500.00"}' >/dev/null
P2=$(get /crypto/prices | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(p['cny_reference_price'] for p in d if p['asset_code']=='BTC'))")
HALF=$(python3 -c "from decimal import Decimal;print((Decimal('$QTY')/2).quantize(Decimal('0.00000001')))")
R=$(post /crypto/orders '{"asset_code":"BTC","account_id":"'$ACC'","network":"Bitcoin","direction":"SELL","quantity":"'$HALF'","trade_password":"135790"}' "$(uuid)")
assert_code "价差卖出" 0 "$R"
RI=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['realized_income'])")
EXPECT=$(python3 -c "
from decimal import Decimal, ROUND_HALF_UP
h=Decimal('$HALF'); p2=Decimal('$P2'); avg=Decimal('$AVG')
amt=(h*p2).quantize(Decimal('0.01'), rounding=ROUND_HALF_UP)
cost=(h*avg).quantize(Decimal('0.01'), rounding=ROUND_HALF_UP)
print(amt-cost)")
[ "$RI" = "$EXPECT" ] && ok "realized=金额−数量×均本（$RI）" || bad "realized 精确值" "$EXPECT" "$RI"
NONZERO=$(python3 -c "from decimal import Decimal;print(Decimal('$RI')!=0)")
[ "$NONZERO" = "True" ] && ok "价差 realized≠0（验证盲区已钉死）" || bad "realized≠0" True "$NONZERO"

echo "=== 4. 用户钱包审核闭环 ==="
ADDR_A='1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa'
ADDR_B='3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy'
# 清理历史在途（夹具：把旧 PENDING 申请置 REJECTED，避免跨轮干扰；不 DELETE）
m "UPDATE user_wallet_change SET status='REJECTED', reject_reason='电池重跑夹具清理' WHERE user_id=(SELECT user_id FROM \`user\` WHERE username='test_u000001') AND status='PENDING'"
m "UPDATE approval_record SET result='REJECTED', reason='电池重跑夹具清理' WHERE biz_type='WALLET_CHANGE' AND result='PENDING' AND applicant_id=(SELECT user_id FROM \`user\` WHERE username='test_u000001')"
# 现有钱包？无则 ADD→审核
WCNT=$(get /crypto/my-wallets | python3 -c "import sys,json;print(len(json.load(sys.stdin)['data']['list']))")
if [ "$WCNT" = "0" ]; then
  R=$(post /crypto/my-wallets '{"asset_code":"BTC","network":"Bitcoin","address":"'$ADDR_A'","label":"电池钱包"}')
  assert_code "钱包 ADD 申请" 0 "$R"
  # 重复 ADD → 40901
  R=$(post /crypto/my-wallets '{"asset_code":"BTC","network":"Bitcoin","address":"'$ADDR_B'"}')
  assert_code "重复 ADD 40901" 40901 "$R"
  # 非法地址 → 40001（先清在途）
  APV=$(aget '/admin/approvals?biz_type=WALLET_CHANGE&result=PENDING' | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['list'][0]['public_id'])")
  apost "/admin/approvals/$APV/approve" '{"reason":"电池审核通过"}' >/dev/null
  R=$(post /crypto/my-wallets '{"asset_code":"ETH","network":"Ethereum","address":"0xZZ"}')
  assert_code "非法地址 40001" 40001 "$R"
fi
# 取 BTC 钱包，MODIFY 到另一地址（按当前地址交替，保可重跑）
WPUB=$(get /crypto/my-wallets | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(w['public_id'] for w in d if w['asset_code']=='BTC'))")
CUR=$(get /crypto/my-wallets | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(w['address'] for w in d if w['asset_code']=='BTC'))")
if [ "$CUR" = "$ADDR_A" ]; then TARGET=$ADDR_B; else TARGET=$ADDR_A; fi
R=$(put "/crypto/my-wallets/$WPUB" '{"new_address":"'$TARGET'","label":"电池修改"}')
assert_code "钱包 MODIFY 申请" 0 "$R"
# 在途重复 MODIFY → 40901（用 TARGET≠当前 CUR，避免先触发「新旧相同 40001」）
R=$(put "/crypto/my-wallets/$WPUB" '{"new_address":"'$TARGET'"}')
assert_code "在途重复 MODIFY 40901" 40901 "$R"
# 他人钱包 → 40301（test_u000002 登录改他人钱包）
rm -f /tmp/cp11-b-jar.txt
curl -s --noproxy "*" -m 20 -c /tmp/cp11-b-jar.txt -H 'Content-Type: application/json' -X POST "$API/auth/login" -d '{"username":"test_u000002","password":"Demo@12345"}' >/dev/null
R=$(curl -s --noproxy "*" -m 20 -b /tmp/cp11-b-jar.txt -H 'Content-Type: application/json' -X PUT "$API/crypto/my-wallets/$WPUB" -d '{"new_address":"'$ADDR_A'"}')
assert_code "他人钱包 40301" 40301 "$R"
# admin 审核通过 → 地址生效
APV=$(aget '/admin/approvals?biz_type=WALLET_CHANGE&result=PENDING' | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['list'][0]['public_id'])")
R=$(apost "/admin/approvals/$APV/approve" '{"reason":"电池修改通过"}')
assert_code "MODIFY 审核通过" 0 "$R"
NEW=$(get /crypto/my-wallets | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(w['address'] for w in d if w['asset_code']=='BTC'))")
[ "$NEW" = "$TARGET" ] && ok "审核后地址生效（$NEW）" || bad "地址生效" "$TARGET" "$NEW"
# 再 MODIFY → 驳回
R=$(put "/crypto/my-wallets/$WPUB" '{"new_address":"'$CUR'"}')
assert_code "再 MODIFY 申请" 0 "$R"
APV=$(aget '/admin/approvals?biz_type=WALLET_CHANGE&result=PENDING' | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['list'][0]['public_id'])")
R=$(apost "/admin/approvals/$APV/reject" '{"reason":"电池驳回测试"}')
assert_code "MODIFY 驳回" 0 "$R"
# 申请记录含全部历史（证明 uk_biz 已规避：同钱包多次申请）
R=$(get '/crypto/my-wallet-applications?page=1&size=50')
assert_code "申请记录查询" 0 "$R"
ACNT=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['total'])")
[ "$ACNT" -ge 3 ] && ok "申请记录≥3 条（多次申请历史保留）" || bad "申请历史" ">=3" "$ACNT"
# 越权：USER 访问管理端审核列表
R=$(get '/admin/approvals?biz_type=WALLET_CHANGE')
assert_code "USER 访问审核列表 40301" 40301 "$R"

echo "=== 5. K线 ==="
# 夹具：3 根固定桶 upsert（重跑幂等）
m "INSERT INTO crypto_kline(asset_id,interval_minutes,bucket_ts,open,high,low,close,volume,quote_currency,source,collected_at) VALUES
((SELECT asset_id FROM crypto_asset WHERE asset_code='BTC'),60,'2026-01-01 00:00:00.000',50000,51000,49500,50500,10,'USDT','okx',NOW(3)),
((SELECT asset_id FROM crypto_asset WHERE asset_code='BTC'),60,'2026-01-01 01:00:00.000',50500,52000,50000,51500,12,'USDT','okx',NOW(3)),
((SELECT asset_id FROM crypto_asset WHERE asset_code='BTC'),60,'2026-01-01 02:00:00.000',51500,51800,50800,51000,8,'USDT','okx',NOW(3))
ON DUPLICATE KEY UPDATE open=VALUES(open),high=VALUES(high),low=VALUES(low),close=VALUES(close)"
R=$(get '/crypto/klines?asset=BTC&interval=60&limit=10')
assert_code "K线查询" 0 "$R"
ASC=$(echo "$R" | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
ts=[k['bucket_ts'] for k in d]
print(ts==sorted(ts) and len(ts)>=3)")
[ "$ASC" = "True" ] && ok "K线升序且≥3 根" || bad "K线升序" True "$ASC"
HL=$(echo "$R" | python3 -c "
import sys,json
from decimal import Decimal
d=json.load(sys.stdin)['data']['list']
print(all(Decimal(k['high'])>=Decimal(k['low']) for k in d))")
[ "$HL" = "True" ] && ok "K线 high>=low" || bad "high>=low" True "$HL"
R=$(get '/crypto/klines?asset=BTC&interval=7')
assert_code "非法 interval 40001" 40001 "$R"
R=$(get '/crypto/klines?asset=DOGE&interval=60')
assert_code "不存在资产 40401" 40401 "$R"

echo "=== 6. 涨跌 ==="
# 两次发布后 change_pct 非空
apost /admin/crypto/prices '{"asset_code":"BTC","usd_price":"63000.00"}' >/dev/null
R=$(get /crypto/prices)
CPCT=$(echo "$R" | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(p['change_pct'] for p in d if p['asset_code']=='BTC'))")
[ "$CPCT" != "None" ] && [ -n "$CPCT" ] && ok "change_pct 非空（$CPCT）" || bad "change_pct" "非空" "$CPCT"

echo ""
echo "=============================="
echo "PASS=$PASS FAIL=$FAIL"
[ "$FAIL" = "0" ] && echo "__CP11_BATTERY_OK__" || echo "__CP11_BATTERY_FAIL__"