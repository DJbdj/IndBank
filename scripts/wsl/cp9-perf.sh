#!/usr/bin/env bash
# =====================================================================
# CP9 第二轮：性能取证（NFR-PERF：查询 P95 1s / 资金 P95 2s@20并发 / 统计 3s）
# 用法: bash scripts/wsl/cp9-perf.sh > docs/cp9-perf-result.txt
# 记录硬件与数据规模；每路径 30 次采样 P50/P95/max。
# =====================================================================
set -uo pipefail
API=http://127.0.0.1:8080/api/v1
ROOT="/mnt/e/Coode_learning/DBwork/IndBank"
CFG="$ROOT/backend/config.json"
U=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['user'])")
P=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['passwd'])")
m() { mariadb -h127.0.0.1 -u"$U" -p"$P" indbank -N -B -e "$1"; }
JAR=/tmp/cp9-perf-jar.txt
rm -f "$JAR"
curl -s --noproxy "*" -m 20 -c "$JAR" -H 'Content-Type: application/json' -X POST "$API/auth/login" \
  -d '{"username":"test_u000001","password":"Demo@12345"}' >/dev/null

echo "=== IndBank 性能取证（$(date '+%F %T')）==="
echo "--- 硬件 ---"
echo "CPU: $(grep -m1 'model name' /proc/cpuinfo | cut -d: -f2 | xargs) × $(nproc)"
echo "MEM: $(grep MemTotal /proc/meminfo | awk '{print $2/1024 " MB"}')"
echo "OS: $(uname -sr) / WSL Kali"
echo "--- 数据规模 ---"
m "SELECT (SELECT COUNT(*) FROM \`user\`) AS users,
          (SELECT COUNT(*) FROM bank_account) AS accounts,
          (SELECT COUNT(*) FROM \`transaction\`) AS txns,
          (SELECT COUNT(*) FROM account_flow) AS flows,
          (SELECT COUNT(*) FROM fund_nav) AS navs"

ACC=$(curl -s --noproxy "*" -m 20 -b "$JAR" "$API/accounts?page=1&size=100" | python3 -c "
import sys,json
d=json.load(sys.stdin)['data']['list']
print(next(a['public_id'] for a in d if a['currency_code']=='CNY' and a['status']=='ACTIVE'))")
TO_NO=$(m "SELECT account_no FROM bank_account WHERE user_id=(SELECT user_id FROM \`user\` WHERE username='test_u000002') AND currency_code='CNY' AND status='ACTIVE' LIMIT 1")

bench() {
  local name="$1"; shift
  local times=()
  for i in $(seq 1 30); do
    local t
    t=$(curl -s --noproxy "*" -m 30 -o /dev/null -w '%{time_total}' "$@")
    times+=("$t")
  done
  python3 -c "
ts=sorted(float(x) for x in '${times[*]}'.split())
n=len(ts)
print(f'$name: P50={ts[n//2]*1000:.0f}ms P95={ts[int(n*0.95)]*1000:.0f}ms max={ts[-1]*1000:.0f}ms (n={n})')"
}

echo "--- 查询路径（30 次采样）---"
bench "交易列表" -b "$JAR" "$API/transactions?page=1&size=20&txn_type=TRANSFER"
bench "账户列表" -b "$JAR" "$API/accounts?page=1&size=100"
bench "统计聚合" -b "$JAR" "$API/stats/transactions"
bench "总资产分块" -b "$JAR" "$API/stats/assets"
bench "外汇牌价" -b "$JAR" "$API/fx/rates"
bench "加密行情" -b "$JAR" "$API/crypto/prices"

echo "--- 资金路径（转账 30 次串行，各 1 元）---"
FTIMES=()
for i in $(seq 1 30); do
  T=$(curl -s --noproxy "*" -m 30 -o /dev/null -w '%{time_total}' -b "$JAR" -H 'Content-Type: application/json' \
    -H "Idempotency-Key: $(python3 -c 'import uuid;print(uuid.uuid4())')" \
    -X POST "$API/transfers" \
    -d "{\"from_account_id\":\"$ACC\",\"to_account_no\":\"$TO_NO\",\"amount\":\"1.00\",\"trade_password\":\"135790\"}")
  FTIMES+=("$T")
done
python3 -c "
ts=sorted(float(x) for x in '${FTIMES[*]}'.split())
n=len(ts)
print(f'转账串行: P50={ts[n//2]*1000:.0f}ms P95={ts[int(n*0.95)]*1000:.0f}ms max={ts[-1]*1000:.0f}ms (n={n})')"

echo "--- 资金路径 20 并发（各 1 元，P95 目标 2s）---"
for i in $(seq 1 20); do
  curl -s --noproxy "*" -m 30 -o /dev/null -w '%{time_total}\n' -b "$JAR" -H 'Content-Type: application/json' \
    -H "Idempotency-Key: $(python3 -c 'import uuid;print(uuid.uuid4())')" \
    -X POST "$API/transfers" \
    -d "{\"from_account_id\":\"$ACC\",\"to_account_no\":\"$TO_NO\",\"amount\":\"1.00\",\"trade_password\":\"135790\"}" &
done > /tmp/cp9-conc-times.txt
wait
python3 -c "
ts=sorted(float(x) for x in open('/tmp/cp9-conc-times.txt').read().split())
n=len(ts)
print(f'转账20并发: P50={ts[n//2]*1000:.0f}ms P95={ts[int(n*0.95)]*1000:.0f}ms max={ts[-1]*1000:.0f}ms (n={n})')"

echo "--- 守恒复核 ---"
DIFF=$(m "SELECT COUNT(*) FROM v_account_balance_check WHERE diff<>0")
echo "diff<>0 计数: $DIFF"
echo "=== 取证结束 ==="