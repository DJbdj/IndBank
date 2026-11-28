#!/usr/bin/env bash
# =====================================================================
# IndBank 数据库备份（CP8/B9，NFR 运维要求）
# 用法: bash scripts/wsl/db-backup.sh [输出目录]
#   默认输出 ~/indbank-backups/indbank-YYYYmmdd-HHMMSS.sql.gz
# 凭据: backend/config.json db_clients[0]（最小权限账号即可 SELECT+LOCK）
# 口径: --single-transaction 一致性快照（InnoDB）+ --routines --triggers
#       --events + SEQUENCE 当前值另存（mariadb-dump 不含序列进度）
# =====================================================================
set -euo pipefail
ROOT="/mnt/e/Coode_learning/DBwork/IndBank"
CFG="$ROOT/backend/config.json"
U=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['user'])")
P=$(python3 -c "import json;print(json.load(open('$CFG'))['db_clients'][0]['passwd'])")
OUT="${1:-$HOME/indbank-backups}"
mkdir -p "$OUT"
TS=$(date +%Y%m%d-%H%M%S)
FILE="$OUT/indbank-$TS.sql.gz"

# mariadb-dump 无 --set-gtid-purged（MySQL 专有，实测 unknown variable）。
# bank_app 无 TRIGGER/EVENT 权限（最小权限），--triggers 会中途 1227 截断 dump
#（实测只出 6 表）→ 数据段用 bank_app；触发器/SP/序列 DDL 从 schema.sql 补附。
mariadb-dump -h127.0.0.1 -u"$U" -p"$P" \
  --single-transaction --skip-triggers indbank 2>"$OUT/dump-err.log" | gzip > "$FILE"
if [ ! -s "$FILE" ] || [ "$(stat -c%s "$FILE")" -lt 100000 ]; then
  echo "BACKUP_FAIL（见 $OUT/dump-err.log）"; cat "$OUT/dump-err.log"; exit 1
fi
# 补附对象 DDL（幂等段：序列 IF NOT EXISTS / CREATE OR REPLACE VIEW / DROP+CREATE SP/触发器）
SCHEMA="$ROOT/database/schema.sql"
OBJFILE="$OUT/indbank-$TS.objects.sql"
sed -n '/^-- 精修追加段/,$p' "$SCHEMA" > "$OBJFILE"
echo "OBJECTS_FILE $OBJFILE"

# 序列进度（dump 不保留 NEXT VALUE 位置；恢复后需 SETVAL 对齐，防编号撞 UNIQUE）。
# bank_app 可读序列表本体（SEQUENCE=1 的 InnoDB 表）：next_not_cached_value 即进度。
SEQFILE="$OUT/indbank-$TS.sequences.sql"
: > "$SEQFILE"
for S in seq_txn seq_app seq_dep seq_wm seq_fd seq_bill seq_fx seq_cr seq_apv seq_job seq_account seq_card; do
  V=$(mariadb -h127.0.0.1 -u"$U" -p"$P" indbank -N -B -e "SELECT next_not_cached_value FROM $S" 2>/dev/null || echo "")
  [ -n "$V" ] && echo "SELECT SETVAL($S, $V);" >> "$SEQFILE"
done

SIZE=$(du -h "$FILE" | cut -f1)
echo "BACKUP_OK $FILE ($SIZE)"
echo "SEQ_FILE $SEQFILE"
sha256sum "$FILE"