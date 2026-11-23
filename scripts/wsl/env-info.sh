#!/usr/bin/env bash
# 输出 WSL 侧版本信息。--stdout 供 Windows 的 env-info.ps1 调用。
set -uo pipefail

emit() {
  echo "发行版          : $(. /etc/os-release; echo "$PRETTY_NAME")"
  echo "内核            : $(uname -r)"
  echo "网络模式        : $(wslinfo --networking-mode 2>/dev/null || echo '未知')"
  echo "g++             : $(g++ --version 2>/dev/null | head -1 || echo '未安装')"
  echo "cmake           : $(cmake --version 2>/dev/null | head -1 || echo '未安装')"
  echo "ccache          : $(ccache --version 2>/dev/null | head -1 || echo '未安装')"
  echo "MariaDB server  : $(mariadbd --version 2>/dev/null || echo '未安装')"
  echo "MariaDB client  : $(mariadb --version 2>/dev/null || echo '未安装')"
  echo "Drogon (apt)    : $(dpkg -s drogon 2>/dev/null | grep -i '^Version' || echo '非 apt 安装或未安装')"
  echo "drogon_ctl      : $(drogon_ctl version 2>/dev/null | grep -iE '^[0-9]+\.' | head -1 || echo '未安装')"
  echo "libmariadb-dev  : $(dpkg -s libmariadb-dev 2>/dev/null | grep -i '^Version' || echo '未安装')"
  echo "libjsoncpp-dev  : $(dpkg -s libjsoncpp-dev 2>/dev/null | grep -i '^Version' || echo '未安装')"
  echo "编译目录        : ${INDBANK_BUILD_DIR:-$HOME/build/indbank-backend}"
  echo ""
  echo "--- /mnt/e 挂载选项（应含 metadata）---"
  mount | grep ' /mnt/e ' || echo '(未挂载或不在 /mnt/e)'
  echo ""
  echo "--- MariaDB 关键变量 ---"
  # -n：非交互。此脚本常被 Windows 侧 env-info.ps1 经 wsl.exe 调用，
  # 无终端可输密码；若 sudo 需要密码必须立即失败而不是挂死等待输入。
  sudo -n mariadb -e "SHOW VARIABLES WHERE Variable_name IN ('version','character_set_server','collation_server','default_storage_engine','bind_address','innodb_flush_log_at_trx_commit','slow_query_log','long_query_time','max_connections');" 2>&1 \
    || echo "(MariaDB 未启动或无免密 sudo 权限——可先在 Kali 终端里 sudo -v 缓存凭据后重跑)"
  echo ""
  echo "--- systemd 状态 ---"
  ps -p 1 -o comm= 2>/dev/null
}

if [ "${1:-}" = "--stdout" ]; then
  emit
else
  ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
  emit > "$ROOT/docs/env-info-wsl.md"
  echo "已写入 $ROOT/docs/env-info-wsl.md"
fi
