#!/usr/bin/env bash
# 编译并启动 IndBank 后端（WSL Kali 侧）
#
# 用法（仓库任意位置）：bash scripts/wsl/dev-backend.sh
#
# 关键约定：源码在 /mnt/e（DrvFs），但编译产物写到 WSL ext4。
# 在 DrvFs 上写几千个 .o 文件比 ext4 慢一个数量级。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
SRC="$ROOT/backend"
BUILD="${INDBANK_BUILD_DIR:-$HOME/build/indbank-backend}"
BUILD_TYPE="${BUILD_TYPE:-Debug}"

echo "→ 仓库 : $ROOT"
echo "→ 源码 : $SRC        (DrvFs)"
echo "→ 产物 : $BUILD      (ext4)"
echo "→ 类型 : $BUILD_TYPE"

if [ ! -f "$SRC/config.json" ]; then
  echo ""
  echo "[FATAL] 缺少 $SRC/config.json"
  echo "        请执行: cd '$SRC' && cp config.example.json config.json"
  echo "        然后把 db_clients[0].passwd 改成 bank_app 的真实密码"
  exit 1
fi

if command -v ccache >/dev/null 2>&1; then
  LAUNCHER=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache)
else
  LAUNCHER=()
  echo "(提示: 未安装 ccache，重复编译会慢。sudo apt install ccache)"
fi

cmake -S "$SRC" -B "$BUILD" -DCMAKE_BUILD_TYPE="$BUILD_TYPE" "${LAUNCHER[@]}"
cmake --build "$BUILD" -j"$(nproc)"

# 让 clangd / VS Code 能解析 Drogon 头文件（依赖 /etc/wsl.conf 的 metadata 选项）
ln -sf "$BUILD/compile_commands.json" "$SRC/compile_commands.json" 2>/dev/null || \
  echo "(提示: compile_commands.json 软链创建失败，检查 /etc/wsl.conf 是否开启 metadata)"

echo ""
echo "→ 启动 API: http://127.0.0.1:8080"
echo "  (mirrored 模式下 Windows 亦可直接访问 localhost:8080)"
exec "$BUILD/indbank_api" "$SRC/config.json"
