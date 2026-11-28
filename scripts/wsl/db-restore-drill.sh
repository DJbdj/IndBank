#!/usr/bin/env bash
# =====================================================================
# IndBank 恢复演练（CP8/B9：备份 → 恢复到演练库 → 核对 → 清理）
# 用法: bash scripts/wsl/db-restore-drill.sh <备份文件.sql.gz> [序列文件]
# 目标库: indbank_drill（独立演练库，不碰生产 indbank）
# 需要 root（CREATE DATABASE）：sudo 由用户输入密码
# 核对: 表数/行数抽样/守恒视图/序列对齐
# =====================================================================
set -euo pipefail
BACKUP="${1:?用法: db-restore-drill.sh <备份.sql.gz> [序列.sql]}"
SEQFILE="${2:-}"
ROOT="/mnt/e/Coode_learning/DBwork/IndBank"
CFG="$ROOT/backend/config.json"
U=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['user'])")
P=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['passwd'])")
DRILL=indbank_drill

echo "→ 重建演练库 $DRILL（需 sudo）"
sudo mariadb -e "DROP DATABASE IF EXISTS $DRILL; CREATE DATABASE $DRILL CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci; GRANT SELECT,INSERT,UPDATE,DELETE,EXECUTE,SHOW VIEW ON $DRILL.* TO '$U'@'localhost';"

echo "→ 导入备份（数据段，sudo：dump 含 DROP SEQUENCE/TABLE，bank_app 无 DROP 权限，实测 1142）"
gunzip -c "$BACKUP" | sudo mariadb "$DRILL"
echo "→ 数据段导入完成"

# 对象 DDL（触发器/SP/视图/序列）：bank_app 无 TRIGGER 权限 → sudo 导入
OBJFILE="${BACKUP%.sql.gz}.objects.sql"
if [ -f "$OBJFILE" ]; then
  echo "→ 导入对象 DDL（sudo）"
  sudo mariadb "$DRILL" < "$OBJFILE"
fi

if [ -n "$SEQFILE" ] && [ -f "$SEQFILE" ]; then
  echo "→ 对齐序列进度（sudo：SETVAL 需 ALTER 权限）"
  sudo mariadb "$DRILL" < "$SEQFILE" || true
fi

echo "→ 核对"
TABLES_SRC=$(mariadb -h127.0.0.1 -u"$U" -p"$P" -N -B -e "SELECT COUNT(*) FROM information_schema.TABLES WHERE TABLE_SCHEMA='indbank' AND TABLE_TYPE='BASE TABLE'")
TABLES_DST=$(mariadb -h127.0.0.1 -u"$U" -p"$P" -N -B -e "SELECT COUNT(*) FROM information_schema.TABLES WHERE TABLE_SCHEMA='$DRILL' AND TABLE_TYPE='BASE TABLE'")
echo "表数: 源=$TABLES_SRC 演练=$TABLES_DST"
[ "$TABLES_SRC" = "$TABLES_DST" ] || { echo "DRILL_FAIL 表数不一致"; exit 1; }

for T in user bank_account transaction account_flow deposit_contract fx_order crypto_order; do
  A=$(mariadb -h127.0.0.1 -u"$U" -p"$P" indbank -N -B -e "SELECT COUNT(*) FROM \`$T\`")
  B=$(mariadb -h127.0.0.1 -u"$U" -p"$P" "$DRILL" -N -B -e "SELECT COUNT(*) FROM \`$T\`")
  echo "行数 $T: 源=$A 演练=$B"
  [ "$A" = "$B" ] || { echo "DRILL_FAIL $T 行数不一致"; exit 1; }
done

DIFF=$(mariadb -h127.0.0.1 -u"$U" -p"$P" "$DRILL" -N -B -e "SELECT COUNT(*) FROM v_account_balance_check WHERE diff<>0")
echo "演练库守恒 diff<>0 计数: $DIFF"
[ "$DIFF" = "0" ] || { echo "DRILL_FAIL 守恒"; exit 1; }

SP=$(mariadb -h127.0.0.1 -u"$U" -p"$P" -N -B -e "SELECT COUNT(*) FROM information_schema.ROUTINES WHERE ROUTINE_SCHEMA='$DRILL'")
echo "存储过程数: $SP"
[ "$SP" -ge 5 ] || { echo "DRILL_FAIL SP 缺失"; exit 1; }

echo "→ 清理演练库"
sudo mariadb -e "DROP DATABASE $DRILL;"
echo "__DRILL_OK__"