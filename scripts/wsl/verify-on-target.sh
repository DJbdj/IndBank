#!/usr/bin/env bash
# 在【运行环境】(WSL Kali) 上执行，验证 indbank_api.bin 是否可加载运行。
# 用法: bash verify-on-target.sh /path/to/indbank_api.bin
set -uo pipefail
BIN="${1:?用法: bash verify-on-target.sh <二进制路径>}"

echo "=== 运行环境 ==="
ldd --version | head -1; uname -m
echo "=== sha256 ==="; sha256sum "$BIN"
echo "=== 缺失依赖（应为空）==="
ldd "$BIN" | grep 'not found' || echo "✅ 无"
echo "=== 产物要求的最高 GLIBC vs 本机提供 ==="
echo -n "需要: "; objdump -T "$BIN" | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1
echo -n "提供: "; strings "$(ldd "$BIN" | awk '/libc\.so/{print $3; exit}')" \
                 | grep -o '^GLIBC_[0-9.]*' | sort -uV | tail -1
echo "=== 白名单库在本机的实际 SONAME ==="
for p in libssl.so.3 libcrypto.so.3 libmariadb.so.3 libz.so.1 libuuid.so.1; do
  printf '%-20s ' "$p"
  ldconfig -p | grep -m1 "$p" || echo "❌ 未找到 —— 需 apt install 对应运行时包"
done
echo "=== 加载器冒烟 ==="
LD_TRACE_LOADED_OBJECTS=1 "$BIN" >/dev/null 2>&1 \
  && echo "✅ 可加载" || echo "❌ 加载失败"
