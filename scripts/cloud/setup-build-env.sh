#!/usr/bin/env bash
# =====================================================================
# IndBank 云端构建节点环境初始化（Ubuntu 24.04 x86_64）
#
# 用途：在云构建机上一键准备「可移植 ELF 后端二进制」所需工具链：
#   - apt 基础工具链与开发库
#   - 源码静态编译 Drogon v1.9.13（含 trantor，PIC 静态库）
#
# 特性：幂等 —— 重复执行不报错、已装好 Drogon 则跳过编译段。
# 约束：禁止 apt upgrade / dist-upgrade / do-release-upgrade。
#       构建节点 glibc（2.39）必须保持 ≤ 运行环境（Kali 2.4x），
#       「旧编新跑」的方向性前提不能被升级破坏。
#
# 用法：bash scripts/cloud/setup-build-env.sh 2>&1 | tee artifacts/setup.log
# =====================================================================
set -euo pipefail

DROGON_VERSION="v1.9.13"
DROGON_SRC="$HOME/drogon-src"
DROGON_BUILD="$HOME/build/drogon"

# 并发度规则（固定）：MemTotal < 8GB → JOBS=2；否则 JOBS=min(nproc,4)。
# 不得用 -j$(nproc)：编 Drogon 时高并发会 OOM 被杀，表现为编译莫名中断。
MEM_KB=$(awk '/MemTotal/{print $2}' /proc/meminfo)
NPROC=$(nproc)
if [ "$MEM_KB" -lt 8388608 ]; then
  JOBS=2
else
  JOBS=$(( NPROC < 4 ? NPROC : 4 ))
fi
echo "→ 并发度 JOBS=$JOBS (nproc=$NPROC, MemTotal=$((MEM_KB / 1024))MB)"

echo "→ [1/5] 安装 apt 依赖包..."
# ⚠️ libmariadb-dev 必须在编译 Drogon 之前装好：
#    否则 Drogon 的 CMake 探测不到 MySQL 客户端库，编译能过，
#    但运行时 getDbClient() 抛异常。这是本项目最容易踩的坑。
sudo apt-get update -y
sudo apt-get install -y \
  build-essential cmake git pkg-config curl unzip rsync ccache file binutils \
  libjsoncpp-dev uuid-dev zlib1g-dev libssl-dev libc-ares-dev \
  libbrotli-dev libyaml-cpp-dev libmariadb-dev libmariadb-dev-compat \
  libargon2-dev libcrypt-dev
# libargon2-dev / libcrypt-dev：D12 密码哈希（Argon2id 首选 / bcrypt 备选）。
# 两者都以【静态库】链入产物（见 sync-backend.ps1 PORTABLE 块），
# 不引入运行环境白名单外的动态依赖。

echo "→ [2/5] 确认 jsoncpp 静态库存在（发行版缺则源码构建）..."
# 实测：Ubuntu 24.04 (noble) 的 libjsoncpp-dev 1.9.5-6build1 不再附带
# libjsoncpp.a（dpkg -L 只有 .so 链接器符号链接）。为保持 Drogon 静态链接
# 目标，用与发行版【同版本】的上游源码构建静态库（版本一致 → 与已安装的
# -dev 头文件 ABI 匹配）。产物装到两个位置：
#   /usr/lib/x86_64-linux-gnu/libjsoncpp.a  —— 与 .so 同目录（配合 [3/5] 的
#                                              隐藏符号链接手法时能被 -l 解析到）
#   /usr/local/lib/libjsoncpp.a             —— 链接器与 find_library 的目录
#                                              搜索顺序先于 /usr/lib，通常无需
#                                              隐藏符号链接即可命中静态库
JSONCPP_A=/usr/lib/x86_64-linux-gnu/libjsoncpp.a
if [ ! -f "$JSONCPP_A" ]; then
  echo "  发行版未提供 libjsoncpp.a，从源码构建 jsoncpp 1.9.5（静态+PIC）..."
  JSONCPP_SRC="$HOME/jsoncpp-src"
  if [ ! -d "$JSONCPP_SRC/.git" ]; then
    rm -rf "$JSONCPP_SRC"
    git clone --depth 1 --branch 1.9.5 https://github.com/open-source-parsers/jsoncpp.git "$JSONCPP_SRC" \
      || git clone --depth 1 --branch 1.9.5 https://github.com/open-source-parsers/jsoncpp.git "$JSONCPP_SRC" \
      || git clone --depth 1 --branch 1.9.5 https://gitee.com/mirrors/jsoncpp.git "$JSONCPP_SRC"
  fi
  cmake -S "$JSONCPP_SRC" -B "$HOME/build/jsoncpp" \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=OFF \
        -DBUILD_STATIC_LIBS=ON \
        -DBUILD_OBJECT_LIBS=OFF \
        -DJSONCPP_WITH_TESTS=OFF \
        -DJSONCPP_WITH_POST_BUILD_UNITTEST=OFF \
        -DJSONCPP_WITH_EXAMPLE=OFF \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON
  cmake --build "$HOME/build/jsoncpp" -j"$JOBS"
  JSONCPP_BUILT=$(find "$HOME/build/jsoncpp" -name 'libjsoncpp.a' | head -1)
  if [ -z "$JSONCPP_BUILT" ]; then
    echo "[FATAL] jsoncpp 静态库构建失败：产物中未找到 libjsoncpp.a" >&2
    exit 1
  fi
  sudo cp "$JSONCPP_BUILT" /usr/lib/x86_64-linux-gnu/libjsoncpp.a
  sudo cp "$JSONCPP_BUILT" /usr/local/lib/libjsoncpp.a
fi
ls -l /usr/lib/x86_64-linux-gnu/libjsoncpp.a /usr/local/lib/libjsoncpp.a

echo "→ [2b/5] 确认密码哈希静态库（D12：Argon2id 首选 / bcrypt 备选）..."
# libargon2-dev（noble 0~20190702）与 libcrypt-dev（libxcrypt 4.4.x）
# 正常都附带 .a。缺 .a 时从源码补建（与 jsoncpp 同法：Release + PIC）。
ARGON2_A=/usr/lib/x86_64-linux-gnu/libargon2.a
if [ ! -f "$ARGON2_A" ] && [ ! -f /usr/local/lib/libargon2.a ]; then
  echo "  发行版未提供 libargon2.a，从源码构建 phc-winner-argon2 20190702（静态+PIC）..."
  ARGON2_SRC="$HOME/argon2-src"
  if [ ! -d "$ARGON2_SRC/.git" ]; then
    rm -rf "$ARGON2_SRC"
    git clone --depth 1 --branch 20190702 https://github.com/p-h-c/phc-winner-argon2.git "$ARGON2_SRC" \
      || git clone --depth 1 --branch 20190702 https://gitee.com/mirrors/phc-winner-argon2.git "$ARGON2_SRC"
  fi
  make -C "$ARGON2_SRC" libargon2.a CFLAGS="-O2 -fPIC -std=c89 -Wall -Wextra"
  sudo cp "$ARGON2_SRC/libargon2.a" /usr/local/lib/libargon2.a
fi
CRYPT_A=/usr/lib/x86_64-linux-gnu/libcrypt.a
if [ ! -f "$CRYPT_A" ] && [ ! -f /usr/local/lib/libcrypt.a ]; then
  echo "[FATAL] 未找到 libcrypt.a（libxcrypt 静态库）。bcrypt 备选方案不可用，停止。" >&2
  exit 1
fi
ls -l /usr/lib/x86_64-linux-gnu/libargon2.a /usr/local/lib/libargon2.a 2>/dev/null || true
ls -l "$CRYPT_A" /usr/local/lib/libcrypt.a 2>/dev/null || true

echo "→ [3/5] 静态编译 Drogon $DROGON_VERSION ..."
if command -v drogon_ctl >/dev/null 2>&1 \
   && [ -f /usr/local/lib/libdrogon.a ] && [ -f /usr/local/lib/libtrantor.a ]; then
  echo "  检测到已安装的 Drogon 静态库，跳过编译段（幂等）"
else
  if [ ! -d "$DROGON_SRC/.git" ]; then
    rm -rf "$DROGON_SRC"
    # GitHub 优先，最多重试 2 次；仍失败改用 gitee 镜像（报告中需注明）
    git clone https://github.com/drogonframework/drogon.git "$DROGON_SRC" \
      || git clone https://github.com/drogonframework/drogon.git "$DROGON_SRC" \
      || git clone https://gitee.com/mirrors/drogon.git "$DROGON_SRC"
  fi
  cd "$DROGON_SRC"
  git checkout "$DROGON_VERSION"
  git submodule update --init --recursive
  # 隐藏 libjsoncpp.so 链接器符号链接，迫使 find_library / -ljsoncpp 解析到
  # 静态库（标准手法、可逆）。只动 -dev 包的链接器符号链接，
  # 【绝不动】运行时 SONAME libjsoncpp.so.25。trap 保证无论成败都还原。
  JSONCPP_SO=/usr/lib/x86_64-linux-gnu/libjsoncpp.so
  restore_jsoncpp_so() {
    if [ -f "$JSONCPP_SO.agent-hidden" ]; then
      sudo mv "$JSONCPP_SO.agent-hidden" "$JSONCPP_SO"
      echo "  已还原 $JSONCPP_SO"
    fi
  }
  trap restore_jsoncpp_so EXIT
  if [ -f "$JSONCPP_SO" ]; then
    sudo mv "$JSONCPP_SO" "$JSONCPP_SO.agent-hidden"
  fi
  # -DBUILD_SHARED_LIBS=OFF：产出静态库
  # -DCMAKE_POSITION_INDEPENDENT_CODE=ON：静态库要链进 PIE 可执行文件。
  #   漏掉会在最终链接时报 "relocation R_X86_64_32 ... can not be used
  #   when making a shared object" —— 看到这个错就是漏了它。
  # 可选依赖裁剪（白名单驱动，对应 agent 提示词步骤 7(c) 的「在 Drogon 层面关掉」）：
  #   项目只需要 HTTP + MariaDB + OpenSSL/zlib/uuid（均在运行环境白名单内）。
  #   构建镜像【预装】了 libpq-dev / libsqlite3-dev，Drogon 会自动检出并让
  #   最终二进制动态依赖 libpq.so.5 / libsqlite3.so.0 —— 超出白名单，必须关。
  #   pg/sqlite 无顶层 option，用 CMAKE_DISABLE_FIND_PACKAGE_<名字> 精确屏蔽
  #   （名字取自 drogon CMakeLists 的 find_package 调用：pg / SQLite3 /
  #   unofficial-sqlite3）。【不要】屏蔽 MySQL / unofficial-libmariadb！
  #   brotli / yaml-cpp / c-ares 有官方开关，直接 OFF（libcares/libbrotli*/
  #   libyaml-cpp 同样超白名单）。c-ares 关闭后 trantor 退回同步 DNS 解析，
  #   本项目（服务端 + MariaDB 连接）不受影响。
  cmake -S . -B "$DROGON_BUILD" \
        -DCMAKE_BUILD_TYPE=Release \
        -DBUILD_SHARED_LIBS=OFF \
        -DBUILD_EXAMPLES=OFF \
        -DBUILD_CTL=ON \
        -DBUILD_TESTING=OFF \
        -DCMAKE_POSITION_INDEPENDENT_CODE=ON \
        -DBUILD_BROTLI=OFF \
        -DBUILD_YAML_CONFIG=OFF \
        -DBUILD_C-ARES=OFF \
        -DCMAKE_DISABLE_FIND_PACKAGE_pg=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_SQLite3=ON \
        -DCMAKE_DISABLE_FIND_PACKAGE_unofficial-sqlite3=ON
  # ⏱️ 本段耗时 15–30 分钟属正常：不要中断、不要重复执行、不要降优化等级。
  cmake --build "$DROGON_BUILD" -j"$JOBS"
  sudo cmake --install "$DROGON_BUILD"
  sudo ldconfig
  restore_jsoncpp_so
  trap - EXIT
fi

echo "→ [4/5] 验证 Drogon 静态库已就位..."
ls -l /usr/local/lib/libdrogon.a /usr/local/lib/libtrantor.a
if find /usr/local/lib /usr/lib \( -name 'libdrogon.so*' -o -name 'libtrantor.so*' \) 2>/dev/null | grep -q .; then
  echo "[FATAL] 发现了 libdrogon.so / libtrantor.so —— BUILD_SHARED_LIBS=OFF 未生效，停止。" >&2
  find /usr/local/lib /usr/lib \( -name 'libdrogon.so*' -o -name 'libtrantor.so*' \) 2>/dev/null >&2
  exit 1
fi

echo "→ [5/5] 环境指纹（真实采集，供写入 BUILD_REPORT.md）..."
# ⚠️ `cmd | head -1` 在 set -o pipefail 下可能因 SIGPIPE 返回 141 杀死脚本
#    （实测 ldd --version 写第二行时 head 已退出 → 141）。一律加 || true。
drogon_ctl version
{ gcc --version | head -1 || true; }
{ cmake --version | head -1 || true; }
{ ldd --version | head -1 || true; }
dpkg -l libjsoncpp25 libjsoncpp-dev libssl3 libssl-dev \
        libmariadb3 libmariadb-dev libargon2-1 libargon2-dev libcrypt-dev 2>/dev/null | grep '^ii' || true

echo "[OK] 构建环境初始化完成 (JOBS=$JOBS)"
