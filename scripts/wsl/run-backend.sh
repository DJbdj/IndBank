#!/usr/bin/env bash
# 启动 IndBank 后端（WSL Kali 侧）—— 只运行预编译二进制，不做任何编译。
#
# 用法（仓库任意位置）：bash scripts/wsl/run-backend.sh
#   可用环境变量覆盖：INDBANK_BIN（二进制路径）、INDBANK_CONFIG（配置路径）
#
# 架构：构建/运行分离 —— 二进制由云端构建节点（Ubuntu 24.04，glibc 2.39）
# 静态化编译，经 scripts/win/sync-backend.ps1 -Direction pull 取回到
# backend/indbank_api.bin。Kali 侧无需任何编译工具链。
# 构建与产物详情见 docs/BUILD_REPORT.md。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="$ROOT/backend"
BIN="${INDBANK_BIN:-$SRC/indbank_api.bin}"
CFG="${INDBANK_CONFIG:-$SRC/config.json}"

echo "→ 仓库   : $ROOT"
echo "→ 二进制 : $BIN"
echo "→ 配置   : $CFG"

# 1) 二进制存在性与执行位（DrvFs 上执行位可能丢失，自动补）
if [ ! -f "$BIN" ]; then
  echo ""
  echo "[FATAL] 找不到二进制: $BIN"
  echo "        请在 Windows 侧执行: powershell -File scripts\\win\\sync-backend.ps1 -Direction pull"
  exit 1
fi
if [ ! -x "$BIN" ]; then
  chmod +x "$BIN" 2>/dev/null || {
    echo "[FATAL] $BIN 无执行权限且自动 chmod 失败，请手动: chmod +x '$BIN'"
    exit 1
  }
  echo "→ 已补执行位 (chmod +x)"
fi

# 2) 完整性校验（sha256 文件存在时）
if [ -f "$SRC/indbank_api.sha256" ]; then
  echo -n "→ 完整性 : "
  (cd "$SRC" && sha256sum -c indbank_api.sha256) || {
    echo "[FATAL] sha256 校验失败，二进制可能损坏，请重新 pull"
    exit 1
  }
fi

# 2b) 字段加密密钥（D2）：从 repo 外密钥文件加载环境变量；缺失拒启
KEYS_ENV="${INDBANK_KEYS_ENV:-$HOME/.config/indbank/keys.env}"
if [ -f "$KEYS_ENV" ]; then
  set -a
  # shellcheck disable=SC1090
  . "$KEYS_ENV"
  set +a
  echo "→ 字段密钥 : $KEYS_ENV"
else
  echo ""
  echo "[FATAL] 缺少字段密钥文件: $KEYS_ENV"
  echo "        生成（密钥不入版本库）:"
  echo "          mkdir -p ~/.config/indbank"
  echo "          printf 'INDBANK_IDCARD_KEY=%s\\nINDBANK_BIDX_KEY=%s\\n' \\"
  echo "            \"\$(openssl rand -hex 32)\" \"\$(openssl rand -hex 32)\" > ~/.config/indbank/keys.env"
  exit 1
fi

# 3) 配置文件检查（含凭据，已被 .gitignore 忽略）
if [ ! -f "$CFG" ]; then
  echo ""
  echo "[FATAL] 缺少 $CFG"
  echo "        请执行: cd '$SRC' && cp config.example.json config.json"
  echo "        然后把 db_clients[0].passwd 改成 bank_app 的真实密码"
  exit 1
fi

# 4) MariaDB 运行状态（仅提示不阻断——/api/health/ping 不依赖数据库）
if command -v systemctl >/dev/null 2>&1 && ! systemctl is-active --quiet mariadb; then
  echo "[WARN] MariaDB 未在运行，/api/health/db 将失败。启动: sudo systemctl start mariadb"
fi

echo ""
echo "→ 启动 API: http://127.0.0.1:8080"
echo "  (mirrored 模式下 Windows 亦可直接访问 localhost:8080)"
exec "$BIN" "$CFG"
