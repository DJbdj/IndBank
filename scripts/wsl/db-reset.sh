#!/usr/bin/env bash
# DROP → 重建 → 导入 schema/seed/testdata
# 对应规划要求："DB 可 drop→重建→导数据"（第11周周六演练）
# 用法: bash scripts/wsl/db-reset.sh
set -euo pipefail

DB="${INDBANK_DB:-indbank}"
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SQLDIR="$ROOT/database"

echo "!! 即将 DROP 并重建数据库 \`$DB\`，现有数据会全部丢失"
read -r -p "确认请输入 yes: " ans
[ "$ans" = "yes" ] || { echo "已取消"; exit 1; }

sudo mariadb -e "DROP DATABASE IF EXISTS \`$DB\`;
                 CREATE DATABASE \`$DB\` CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;"
echo "→ 已重建空库 $DB (utf8mb4 / utf8mb4_unicode_ci)"

for f in schema.sql seed.sql testdata.sql; do
  if [ -f "$SQLDIR/$f" ]; then
    # CRLF 检查：会导致存储过程 DELIMITER 解析失败
    if grep -qU $'\r' "$SQLDIR/$f" 2>/dev/null; then
      echo "!! $f 含 CRLF 换行，导入可能失败（.gitattributes 是否生效？）"
      sed -i 's/\r$//' "$SQLDIR/$f"
      echo "   已就地修正为 LF"
    fi
    echo "→ 导入 $f"
    sudo mariadb "$DB" < "$SQLDIR/$f"
  else
    echo "·· 跳过 $f（文件尚未创建）"
  fi
done

echo ""
echo "→ 当前表清单:"
sudo mariadb "$DB" -e "SHOW TABLES;"
echo "[OK] 重建完成"
