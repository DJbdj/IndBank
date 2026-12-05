#!/usr/bin/env bash
# =====================================================================
# CP6–CP9 真机分支测试电池（WSL Kali 内执行）
# 用法: bash scripts/wsl/cp6-9-battery.sh
# 前置: 后端运行中；CP1-5 迁移已执行；admin 密码 Admin@CP12345（或 seed 首登改密）
# =====================================================================
set -uo pipefail
API=http://127.0.0.1:8080/api/v1
ROOT="/mnt/e/Coode_learning/DBwork/IndBank"
CFG="$ROOT/backend/config.json"
U=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['user'])")
P=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['passwd'])")
m() { mariadb -h127.0.0.1 -u"$U" -p"$P" indbank -N -B -e "$1"; }
JAR=/tmp/cp69-jar.txt
AJAR=/tmp/cp69-admin-jar.txt
PASS=0; FAIL=0
ok()   { PASS=$((PASS+1)); echo "PASS  $1"; }
bad()  { FAIL=$((FAIL+1)); echo "FAIL  $1  (期望 $2, 实际 $3)"; }
assert_code() {
  local got; got=$(echo "$3" | python3 -c "import sys,json;print(json.load(sys.stdin)['code'])" 2>/dev/null || echo PARSE_ERR)
  if [ "$got" = "$2" ]; then ok "$1"; else bad "$1" "$2" "$got"; fi
}
uuid() { python3 -c "import uuid;print(uuid.uuid4())"; }
post() { curl -s --noproxy "*" -m 20 -b "$JAR" -c "$JAR" -H 'Content-Type: application/json' ${3:+-H "Idempotency-Key: $3"} -X POST "$API$1" -d "$2"; }
get()  { curl -s --noproxy "*" -m 20 -b "$JAR" -c "$JAR" "$API$1"; }
apost() { curl -s --noproxy "*" -m 30 -b "$AJAR" -H 'Content-Type: application/json' -X POST "$API$1" -d "$2"; }
aget()  { curl -s --noproxy "*" -m 20 -b "$AJAR" "$API$1"; }
aput()  { curl -s --noproxy "*" -m 20 -b "$AJAR" -H 'Content-Type: application/json' -X PUT "$API$1" -d "$2"; }

echo "=== 0. 登录 ==="
rm -f "$JAR" "$AJAR"
R=$(post /auth/login '{"username":"test_u000001","password":"Demo@12345"}')
assert_code "用户登录" 0 "$R"
ACC=$(get '/accounts?page=1&size=100' | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(a['public_id'] for a in d if a['currency_code']=='CNY' and a['status']=='ACTIVE'))")
RA=$(curl -s --noproxy "*" -m 20 -c "$AJAR" -H 'Content-Type: application/json' -X POST "$API/admin/auth/login" -d '{"username":"admin","password":"Admin@CP12345"}')
CODE=$(echo "$RA" | python3 -c "import sys,json;print(json.load(sys.stdin)['code'])" 2>/dev/null || echo ERR)
if [ "$CODE" != "0" ]; then
  RA=$(curl -s --noproxy "*" -m 20 -c "$AJAR" -H 'Content-Type: application/json' -X POST "$API/admin/auth/login" -d '{"username":"admin","password":"Admin@12345"}')
  MUST=$(echo "$RA" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['user']['must_change_password'])" 2>/dev/null || echo False)
  if [ "$MUST" = "True" ]; then
    curl -s --noproxy "*" -m 20 -b "$AJAR" -H 'Content-Type: application/json' -X PUT "$API/auth/password" \
      -d '{"old_password":"Admin@12345","new_password":"Admin@CP12345","confirm_password":"Admin@CP12345"}' >/dev/null
    RA=$(curl -s --noproxy "*" -m 20 -c "$AJAR" -H 'Content-Type: application/json' -X POST "$API/admin/auth/login" -d '{"username":"admin","password":"Admin@CP12345"}')
  fi
fi
assert_code "管理员登录" 0 "$RA"

echo "=== CP6 外汇 ==="
R=$(get /fx/rates)
assert_code "牌价查询" 0 "$R"
EXPIRED=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['expired'])")
# 可重跑前置：CP10 口径「当日发布即有效」（published_at 落在数据库当日）。
# 跨日重跑时昨日批次过期 → 管理员手动发布兜底（预研三级降级最后一级）。
if [ "$EXPIRED" = "True" ]; then
  apost /admin/fx/rates '{"items":[{"currency_code":"USD","spot_buy":"664.00","spot_sell":"668.00","boc_conversion":"670.00"},{"currency_code":"EUR","spot_buy":"770.00","spot_sell":"776.00","boc_conversion":"773.00"},{"currency_code":"JPY","spot_buy":"4.4000","spot_sell":"4.4400","boc_conversion":"4.4200"},{"currency_code":"GBP","spot_buy":"900.00","spot_sell":"907.00","boc_conversion":"903.00"},{"currency_code":"HKD","spot_buy":"85.20","spot_sell":"85.60","boc_conversion":"85.40"}],"remark":"CP6 电池重跑兜底发布"}' >/dev/null
  R=$(get /fx/rates)
  EXPIRED=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['expired'])")
fi
[ "$EXPIRED" = "False" ] && ok "牌价有效（自动采集或重跑兜底）" || bad "牌价有效" "False" "$EXPIRED"
# USD 账户（test_u000001 已有；若无则走开户审核）
USD_ACC=$(get '/accounts?page=1&size=100' | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next((a['public_id'] for a in d if a['currency_code']=='USD' and a['status']=='ACTIVE'),''))")
if [ -z "$USD_ACC" ]; then
  R=$(post /account-applications '{"currency_code":"USD"}')
  APV=$(aget '/admin/approvals?biz_type=ACCOUNT_OPEN&result=PENDING' | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['list'][0]['public_id'])")
  apost "/admin/approvals/$APV/approve" '{"reason":"CP6 电池开户"}' >/dev/null
  USD_ACC=$(get '/accounts?page=1&size=100' | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(a['public_id'] for a in d if a['currency_code']=='USD' and a['status']=='ACTIVE'))")
fi
echo "USD 账户: $USD_ACC"
# 确保 CNY 余额充足（模拟入金）
post "/accounts/$ACC/simulated-deposit" '{"amount":"20000.00"}' "$(uuid)" >/dev/null
# 报价：购汇
R=$(post /fx/quotes '{"direction":"BUY_FOREX","from_currency":"CNY","to_currency":"USD","from_amount":"6700.00"}')
assert_code "购汇报价" 0 "$R"
QID=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quote_id'])")
RATE_TYPE=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['rate_type'])")
[ "$RATE_TYPE" = "SPOT_SELL" ] && ok "购汇用现汇卖出价" || bad "购汇价类型" "SPOT_SELL" "$RATE_TYPE"
EST=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['to_amount_estimated'])")
echo "  预计到账 $EST USD"
# 成交
R=$(post /fx/orders "{\"quote_id\":\"$QID\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "购汇成交" 0 "$R"
TO_AMT=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['to_amount'])")
[ "$TO_AMT" = "$EST" ] && ok "成交金额=报价快照（不重算）" || bad "快照一致" "$EST" "$TO_AMT"
# 报价复用拒绝
R=$(post /fx/orders "{\"quote_id\":\"$QID\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "报价已成交复用 40901" 40901 "$R"
# 幂等回放
K=$(uuid)
R=$(post /fx/quotes '{"direction":"SELL_FOREX","from_currency":"USD","to_currency":"CNY","from_amount":"100.00"}')
QID2=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quote_id'])")
RT2=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['rate_type'])")
[ "$RT2" = "SPOT_BUY" ] && ok "结汇用现汇买入价" || bad "结汇价类型" "SPOT_BUY" "$RT2"
R1=$(post /fx/orders "{\"quote_id\":\"$QID2\",\"trade_password\":\"135790\"}" "$K")
R2=$(post /fx/orders "{\"quote_id\":\"$QID2\",\"trade_password\":\"135790\"}" "$K")
T1=$(echo "$R1" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['order_no'])")
T2=$(echo "$R2" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['order_no'])")
[ "$T1" = "$T2" ] && ok "结汇幂等回放同单" || bad "幂等回放" "$T1" "$T2"
# 过期报价（SQL 改 expires_at）
R=$(post /fx/quotes '{"direction":"BUY_FOREX","from_currency":"CNY","to_currency":"EUR","from_amount":"100.00"}')
QID3=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quote_id'])")
m "UPDATE fx_quote SET created_at=DATE_SUB(NOW(3),INTERVAL 120 SECOND), expires_at=DATE_SUB(NOW(3),INTERVAL 60 SECOND) WHERE public_id='$QID3'"
R=$(post /fx/orders "{\"quote_id\":\"$QID3\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "过期报价 40005" 40005 "$R"
# 外币间直兑拒绝（P2 不做）
R=$(post /fx/quotes '{"direction":"BUY_FOREX","from_currency":"USD","to_currency":"EUR","from_amount":"100.00"}')
assert_code "外币间直兑 40001" 40001 "$R"
# 余额不足
R=$(post /fx/quotes '{"direction":"BUY_FOREX","from_currency":"CNY","to_currency":"USD","from_amount":"99999999.00"}')
QID4=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quote_id'])")
R=$(post /fx/orders "{\"quote_id\":\"$QID4\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "余额不足 40004" 40004 "$R"
# 超限额（单笔 FX 默认 5 万等值）
R=$(post /fx/quotes '{"direction":"BUY_FOREX","from_currency":"CNY","to_currency":"USD","from_amount":"60000.00"}')
QID5=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quote_id'])")
R=$(post /fx/orders "{\"quote_id\":\"$QID5\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "超单笔 FX 限额 40003" 40003 "$R"
# 他人报价
rm -f /tmp/cp69-b-jar.txt
curl -s --noproxy "*" -m 20 -c /tmp/cp69-b-jar.txt -H 'Content-Type: application/json' -X POST "$API/auth/login" -d '{"username":"test_u000002","password":"Demo@12345"}' >/dev/null
R=$(post /fx/quotes '{"direction":"BUY_FOREX","from_currency":"CNY","to_currency":"USD","from_amount":"100.00"}')
QID6=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quote_id'])")
R=$(curl -s --noproxy "*" -m 20 -b /tmp/cp69-b-jar.txt -H 'Content-Type: application/json' -H "Idempotency-Key: $(uuid)" -X POST "$API/fx/orders" -d "{\"quote_id\":\"$QID6\",\"trade_password\":\"246801\"}")
assert_code "他人报价 40301" 40301 "$R"
R=$(get '/fx/orders?page=1&size=20')
assert_code "兑换记录" 0 "$R"
# JPY 精度（0 位）：先开 JPY 户
JPY_ACC=$(get '/accounts?page=1&size=100' | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next((a['public_id'] for a in d if a['currency_code']=='JPY' and a['status']=='ACTIVE'),''))")
if [ -z "$JPY_ACC" ]; then
  post /account-applications '{"currency_code":"JPY"}' >/dev/null
  APV=$(aget '/admin/approvals?biz_type=ACCOUNT_OPEN&result=PENDING' | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['list'][0]['public_id'])")
  apost "/admin/approvals/$APV/approve" '{"reason":"CP6 JPY 开户"}' >/dev/null
fi
R=$(post /fx/quotes '{"direction":"BUY_FOREX","from_currency":"CNY","to_currency":"JPY","from_amount":"100.00"}')
QJ=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quote_id'])")
R=$(post /fx/orders "{\"quote_id\":\"$QJ\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "JPY 购汇成交" 0 "$R"
JPY_AMT=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['to_amount'])")
python3 -c "
from decimal import Decimal
a=Decimal('$JPY_AMT')
assert a == a.to_integral_value(), a
print('JPY 整数位 OK:', a)" && ok "JPY 0 位精度（BR-FX-05）" || bad "JPY 精度" "整数" "$JPY_AMT"
# 管理端：手动发布 / 波动确认 / 采集 / 数据源
R=$(apost /admin/fx/rates '{"items":[{"currency_code":"USD","spot_buy":"664.00","spot_sell":"668.00","boc_conversion":"670.00"}],"remark":"CP6 电池手动发布"}')
assert_code "手动发布牌价" 0 "$R"
R=$(aget '/admin/fx/rates?page=1&size=10')
assert_code "批次列表" 0 "$R"
R=$(apost /admin/fx/collect '{}')
assert_code "手动触发采集" 0 "$R"
R=$(aget /admin/market-sources)
assert_code "数据源列表" 0 "$R"
R=$(aput /admin/market-sources/2 '{"status":"DISABLED"}')
assert_code "数据源停用" 0 "$R"
aput /admin/market-sources/2 '{"status":"ACTIVE"}' >/dev/null
# 恢复自动批次为 active（手动发布覆盖了 auto；重新采集或 SQL 恢复最新 auto）
m "UPDATE fx_rate_batch SET status='superseded' WHERE status='active'"
m "UPDATE fx_rate_batch SET status='active' WHERE batch_id=(SELECT t FROM (SELECT MAX(batch_id) AS t FROM fx_rate_batch WHERE source_type='auto_boc') x)"

echo "=== CP7 加密货币 ==="
R=$(get /crypto/prices)
assert_code "行情查询" 0 "$R"
# 管理员发布 BTC/ETH 手动价（运行环境外源不可达，三级降级兜底）
R=$(apost /admin/crypto/prices '{"asset_code":"BTC","usd_price":"61471.00"}')
assert_code "BTC 手动价发布" 0 "$R"
CNY_REF=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['cny_reference_price'])")
echo "  BTC CNY 参考价=$CNY_REF"
R=$(apost /admin/crypto/prices '{"asset_code":"ETH","usd_price":"1724.28"}')
assert_code "ETH 手动价发布" 0 "$R"
R=$(get /crypto/prices)
FRESH=$(echo "$R" | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(all(not p['expired'] for p in d))")
[ "$FRESH" = "True" ] && ok "发布后行情有效" || bad "行情有效" "True" "$FRESH"
# 可重跑前置：同日多轮电池 CRYPTO_BUY 日累计（默认 5 万）会耗尽 →
# 5000 买入 40003 正确拒绝但电池 FAIL（CP10 实测第 5 轮暴露）。
# 夹具复位当日累计（user_limit 是限额计数器非资金交易，不违反 AGENTS §8；
# 与信用卡额度夹具同性质；跨日时 checkLimit 本就会惰性重置）。
m "UPDATE user_limit SET used_amount=0, used_date=CURDATE() WHERE user_id=(SELECT user_id FROM \`user\` WHERE username='test_u000001') AND txn_type='CRYPTO_BUY'"
# 买入
R=$(post /crypto/orders "{\"asset_code\":\"BTC\",\"account_id\":\"$ACC\",\"network\":\"Bitcoin\",\"direction\":\"BUY\",\"amount\":\"5000.00\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "BTC 买入" 0 "$R"
QTY=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['quantity'])")
echo "  买入数量=$QTY"
# 超持仓卖出
R=$(post /crypto/orders "{\"asset_code\":\"BTC\",\"account_id\":\"$ACC\",\"network\":\"Bitcoin\",\"direction\":\"SELL\",\"quantity\":\"999.00000000\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "超持仓卖出 40004" 40004 "$R"
# 卖出一半（已实现收益）
HALF=$(python3 -c "from decimal import Decimal;print((Decimal('$QTY')/2).quantize(Decimal('0.00000001')))")
R=$(post /crypto/orders "{\"asset_code\":\"BTC\",\"account_id\":\"$ACC\",\"network\":\"Bitcoin\",\"direction\":\"SELL\",\"quantity\":\"$HALF\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "BTC 卖出" 0 "$R"
RI=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data'].get('realized_income',''))")
[ -n "$RI" ] && ok "卖出已实现收益字段存在（$RI）" || bad "已实现收益" "非空" "$RI"
# 幂等
K=$(uuid)
R1=$(post /crypto/orders "{\"asset_code\":\"ETH\",\"account_id\":\"$ACC\",\"network\":\"Ethereum\",\"direction\":\"BUY\",\"amount\":\"1000.00\",\"trade_password\":\"135790\"}" "$K")
R2=$(post /crypto/orders "{\"asset_code\":\"ETH\",\"account_id\":\"$ACC\",\"network\":\"Ethereum\",\"direction\":\"BUY\",\"amount\":\"1000.00\",\"trade_password\":\"135790\"}" "$K")
T1=$(echo "$R1" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['order_no'])")
T2=$(echo "$R2" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['order_no'])")
[ "$T1" = "$T2" ] && ok "加密买入幂等回放" || bad "幂等回放" "$T1" "$T2"
# 行情过期拒绝（SQL 改 collected_at）
m "UPDATE crypto_price SET collected_at=DATE_SUB(NOW(3),INTERVAL 61 MINUTE) WHERE asset_id=(SELECT asset_id FROM crypto_asset WHERE asset_code='BTC')"
R=$(post /crypto/orders "{\"asset_code\":\"BTC\",\"account_id\":\"$ACC\",\"network\":\"Bitcoin\",\"direction\":\"BUY\",\"amount\":\"100.00\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "行情过期 40005" 40005 "$R"
apost /admin/crypto/prices '{"asset_code":"BTC","usd_price":"61500.00"}' >/dev/null
# 资产停用
R=$(aput /admin/crypto/assets/BTC '{"is_active":false}')
assert_code "资产停用" 0 "$R"
R=$(post /crypto/orders "{\"asset_code\":\"BTC\",\"account_id\":\"$ACC\",\"network\":\"Bitcoin\",\"direction\":\"BUY\",\"amount\":\"100.00\",\"trade_password\":\"135790\"}" "$(uuid)")
assert_code "停用资产交易 40902" 40902 "$R"
aput /admin/crypto/assets/BTC '{"is_active":true}' >/dev/null
R=$(get '/crypto/positions?page=1&size=20')
assert_code "加密持仓" 0 "$R"
R=$(get '/crypto/orders?page=1&size=20')
assert_code "加密订单" 0 "$R"
R=$(get /crypto/wallets)
assert_code "演示钱包" 0 "$R"
# 钱包地址校验
R=$(apost /admin/wallets '{"asset_code":"BTC","network":"Bitcoin","address":"0x0000000000000000000000000000000000000000"}')
assert_code "地址网络不匹配 40001" 40001 "$R"
R=$(aget /admin/wallets)
assert_code "管理端钱包列表" 0 "$R"
R=$(aget /admin/crypto/assets)
assert_code "管理端资产列表" 0 "$R"

echo "=== CP8 扩展统计 + 系统参数 ==="
R=$(get /stats/assets)
assert_code "总资产分块" 0 "$R"
TOTAL=$(echo "$R" | python3 -c "import sys,json;print(json.load(sys.stdin)['data']['total_cny_equivalent'])")
echo "  总资产 CNY 等值=$TOTAL"
R=$(get /stats/fx)
assert_code "外汇统计" 0 "$R"
R=$(get /stats/crypto)
assert_code "加密统计" 0 "$R"
R=$(aget /admin/system-config)
assert_code "系统参数查询" 0 "$R"
R=$(aput /admin/system-config/fx_quote_ttl '{"config_value":"90"}')
assert_code "参数范围内调整" 0 "$R"
R=$(aput /admin/system-config/fx_quote_ttl '{"config_value":"999"}')
assert_code "参数超范围 40001" 40001 "$R"
R=$(aput /admin/system-config/page_size '{"config_value":"30/100"}')
assert_code "固定参数拒调 40001" 40001 "$R"
aput /admin/system-config/fx_quote_ttl '{"config_value":"60"}' >/dev/null
R=$(get /admin/system-config)
assert_code "用户访问参数 40301" 40301 "$R"

echo "=== CP9 第二轮：并发/幂等/守恒 ==="
# 同账户并发扣款（10 并发转账各 100 元，余额守卫不超支）
BAL_BEFORE=$(m "SELECT balance FROM bank_account WHERE public_id='$ACC'")
TO_NO=$(m "SELECT account_no FROM bank_account WHERE user_id=(SELECT user_id FROM \`user\` WHERE username='test_u000002') AND currency_code='CNY' AND status='ACTIVE' LIMIT 1")
for i in $(seq 1 10); do
  post /transfers "{\"from_account_id\":\"$ACC\",\"to_account_no\":\"$TO_NO\",\"amount\":\"100.00\",\"trade_password\":\"135790\"}" "$(uuid)" > /tmp/cp69-conc-$i.json &
done
wait
SUCC=0
for i in $(seq 1 10); do
  C=$(python3 -c "import json;print(json.load(open('/tmp/cp69-conc-$i.json'))['code'])" 2>/dev/null || echo ERR)
  [ "$C" = "0" ] && SUCC=$((SUCC+1))
done
BAL_AFTER=$(m "SELECT balance FROM bank_account WHERE public_id='$ACC'")
DIFF=$(python3 -c "from decimal import Decimal;print(Decimal('$BAL_BEFORE')-Decimal('$BAL_AFTER'))")
EXPECT=$(python3 -c "from decimal import Decimal;print(Decimal($SUCC)*100)")
DIFF_OK=$(python3 -c "from decimal import Decimal;print(Decimal('$DIFF')==Decimal('$EXPECT'))")
[ "$DIFF_OK" = "True" ] && ok "并发 10 笔扣款一致（成功 $SUCC，扣 $DIFF）" || bad "并发扣款" "$EXPECT" "$DIFF"
# 同幂等键并发（10 并发同键同内容 → 只成交一次）
# 断言用本轮起始时刻做窗口下界：固定「近2分钟」会把上一轮同额交易算进来
# （CP9 实测假阳性：10 响应同一 TXN 却 COUNT=2）
IDEM_T0=$(m "SELECT DATE_FORMAT(NOW(3),'%Y-%m-%d %H:%i:%s.%f')")
K=$(uuid)
for i in $(seq 1 10); do
  post /transfers "{\"from_account_id\":\"$ACC\",\"to_account_no\":\"$TO_NO\",\"amount\":\"50.00\",\"trade_password\":\"135790\"}" "$K" > /tmp/cp69-idem-$i.json &
done
wait
IDEM_SUCC=0; IDEEM_ORDERS=""
for i in $(seq 1 10); do
  C=$(python3 -c "import json;print(json.load(open('/tmp/cp69-idem-$i.json'))['code'])" 2>/dev/null || echo ERR)
  [ "$C" = "0" ] && IDEM_SUCC=$((IDEM_SUCC+1))
done
ORDERS=$(m "SELECT COUNT(*) FROM \`transaction\` WHERE user_id=(SELECT user_id FROM bank_account WHERE public_id='$ACC') AND txn_type='TRANSFER' AND amount=50.00 AND txn_time>='$IDEM_T0'")
[ "$ORDERS" = "1" ] && ok "同键并发只成交一次（回放 $IDEM_SUCC 次）" || bad "幂等并发" "1" "$ORDERS"
# 守恒
DIFF=$(m "SELECT COUNT(*) FROM v_account_balance_check WHERE diff<>0")
[ "$DIFF" = "0" ] && ok "v_account_balance_check diff=0" || bad "守恒核对" "0" "$DIFF"
# 信用卡额度守恒：used_limit = SUM(CARD_PAY) - SUM(CARD_REPAY)
CARD_DIFF=$(m "SELECT COUNT(*) FROM credit_card c WHERE c.used_limit <> GREATEST(0, IFNULL((SELECT SUM(t.amount) FROM \`transaction\` t WHERE t.card_id=c.card_id AND t.txn_type='CARD_PAY' AND t.status='SUCCESS'),0) - IFNULL((SELECT SUM(t.amount) FROM \`transaction\` t WHERE t.card_id=c.card_id AND t.txn_type='CARD_REPAY' AND t.status='SUCCESS'),0))")
[ "$CARD_DIFF" = "0" ] && ok "信用卡额度守恒" || bad "额度守恒" "0" "$CARD_DIFF"

echo ""
echo "=============================="
echo "PASS=$PASS FAIL=$FAIL"
[ "$FAIL" = "0" ] && echo "__BATTERY_OK__" || echo "__BATTERY_FAIL__"