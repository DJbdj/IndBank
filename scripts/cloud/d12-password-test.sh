#!/usr/bin/env bash
# =====================================================================
# D12 密码哈希库实测（云构建节点执行，报告 8.2.1 验证计划第 1/3 项）
# 前置：setup-build-env.sh 已装 libargon2-dev / libcrypt-dev（静态库）。
# 产出：标准向量 + seed 凭据 + argon2 CLI 交叉验证 + 耗时 + ldd 白名单自检。
# =====================================================================
set -uo pipefail
cd "$HOME/indbank" || exit 1

echo "=== [1] 编译独立测试（静态 argon2 + 静态 crypt，与产物同链接方式）==="
g++ -std=c++20 -O2 -DINDBANK_HAVE_ARGON2=1 -DINDBANK_HAVE_CRYPT=1 \
  -I backend backend/tests/test_password.cc backend/services/PasswordService.cc \
  /usr/lib/x86_64-linux-gnu/libargon2.a /usr/lib/x86_64-linux-gnu/libcrypt.a \
  -lcrypto -static-libstdc++ -static-libgcc -o /tmp/test_password || exit 1
echo "BUILD_OK"

echo "=== [2] 动态依赖白名单自检（应只有 vdso/libcrypto/libc 等基础库）==="
ldd /tmp/test_password

echo "=== [3] argon2 CLI 交叉向量（独立实现，m=2^16KiB=64MiB t=3 p=1）==="
sudo apt-get install -y argon2 > /tmp/argon2-apt.log 2>&1 || true
CLI=$(echo -n "Demo@12345" | argon2 "0123456789abcdef" -id -t 3 -m 16 -p 1 -l 32 -e 2>/dev/null || true)
echo "CLI_HASH=$CLI"

echo "=== [4] 运行测试（seed demo_a 凭据 + CLI 向量）==="
/tmp/test_password \
  '$2b$12$QB6nS11gDhYudaCl5oizZukGNGvsFgj16aE7OLqQ30NlUvatEHNvC' \
  'Demo@12345' \
  "$CLI"
RC=$?
echo "TEST_EXIT=$RC"
exit $RC