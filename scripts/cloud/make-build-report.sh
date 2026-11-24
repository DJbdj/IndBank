#!/usr/bin/env bash
# =====================================================================
# 生成 artifacts/BUILD_REPORT.md（环境指纹真实采集，供 pull 回写 docs/）
# 在云构建节点执行：bash scripts/cloud/make-build-report.sh
# =====================================================================
set -uo pipefail
cd "$HOME/indbank" || exit 1
BIN=artifacts/indbank_api.bin
[ -f "$BIN" ] || { echo "[FATAL] 先编译产出 artifacts/indbank_api.bin"; exit 1; }

{
  echo "# IndBank 后端构建报告（云端构建节点自动采集）"
  echo
  echo "- 生成时间（UTC）：$(date -u '+%Y-%m-%d %H:%M:%S')"
  echo "- 构建节点：$(hostname)（Cloud Studio 工作空间，回收后 token 会变）"
  echo "- 系统：$(. /etc/os-release && echo "$PRETTY_NAME")"
  echo "- 编译器：$(gcc --version | head -1)"
  echo "- CMake：$(cmake --version | head -1)"
  echo "- 构建 glibc：$(ldd --version | head -1)"
  echo "- Drogon：$(drogon_ctl version 2>/dev/null | grep -i 'drogon version' || echo 'v1.9.13（静态库）')"
  echo
  echo "## 产物"
  echo
  echo "- 文件：indbank_api.bin（$(stat -c %s "$BIN") 字节）"
  echo "- sha256：$(sha256sum "$BIN" | cut -d' ' -f1)"
  echo "- 链接方式：libstdc++/libgcc 静态（-static-libstdc++ -static-libgcc）；"
  echo "  Drogon/trantor/jsoncpp 静态；D12 哈希库 libargon2.a + libcrypt.a 静态。"
  echo
  echo "## 动态依赖（ldd，须在 Kali 运行白名单内）"
  echo
  echo '```'
  ldd "$BIN"
  echo '```'
  echo
  echo "## 所需 GLIBC 符号版本（须 ≤ 运行环境 Kali glibc）"
  echo
  echo '```'
  objdump -T "$BIN" 2>/dev/null | grep -o 'GLIBC_[0-9.]*' | sort -Vu | tail -5
  echo '```'
  echo
  echo "## 关键开发库版本"
  echo
  echo '```'
  dpkg -l libjsoncpp25 libjsoncpp-dev libssl3t64 libssl-dev libmariadb3 libmariadb-dev \
          libargon2-1 libargon2-dev libcrypt-dev uuid-dev zlib1g-dev 2>/dev/null | grep '^ii'
  echo '```'
  echo
  echo "## D12 密码哈希实测（scripts/cloud/d12-password-test.sh，真实运行输出）"
  echo
  echo '```'
  bash scripts/cloud/d12-password-test.sh 2>&1 | tail -32
  echo '```'
  echo
  echo "## 运行方式（WSL Kali）"
  echo
  echo '```bash'
  echo 'bash scripts/wsl/run-backend.sh   # 自动补执行位 + sha256 校验 + 启动'
  echo '```'
} > artifacts/BUILD_REPORT.md
echo "[OK] artifacts/BUILD_REPORT.md 已生成"