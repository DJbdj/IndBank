# IndBank · 个人网上银行系统

数据库课程设计（任务3：网上银行）实现。前后端分离架构。

## 技术栈

| 层次 | 技术 | 运行位置 |
|---|---|---|
| 前端 | React + TypeScript + Vite + Ant Design | **Windows** |
| 路由 / 状态 | React Router / Zustand | Windows |
| 请求 / 图表 | Axios / ECharts | Windows |
| 测试 | Vitest + React Testing Library | Windows |
| 后端 | C++20 + Drogon + CMake | 云端构建 → **WSL Kali** 运行 |
| 数据库 | MariaDB + InnoDB（utf8mb4） | **WSL Kali** |
| 包管理 | Bun（锁文件 `bun.lock`） | Windows |

## 运行拓扑

```text
Windows 浏览器
    ↓ http://localhost:5173
Windows: Vite dev server (React + TS)
    ↓ /api 代理
WSL Kali: Drogon API  :8080
    ↓ 127.0.0.1:3306
WSL Kali: MariaDB (indbank)
```

WSL 使用 **mirrored 网络模式**，Windows 与 WSL 双向 `localhost` 直通。
后端采用**构建/运行分离**：源码上传云端构建节点（Ubuntu 24.04）静态化编译，
产物 `backend/indbank_api.bin` 取回后在 Kali 裸跑，Kali 不装编译工具链。
详见 `docs/环境说明.md` 与 `docs/BUILD_REPORT.md`。

## 快速启动（已有产物与数据库）

日常开发只需三步，按顺序执行：

```bash
# ① WSL Kali —— 启动数据库（sudo 需本人输密码）
sudo systemctl start mariadb
```

```bash
# ② WSL Kali —— 启动后端（只运行预编译产物，自动 sha256 校验，
#                 并随启加密货币报价采集：启动采集一次，在线期间每小时刷新一次）
cd /mnt/e/Coode_learning/DBwork/IndBank
bash scripts/wsl/run-backend.sh
# → http://127.0.0.1:8080（mirrored 下 Windows 亦可访问 localhost:8080）
```

```powershell
# ③ Windows —— 启动前端（先探测后端在线，再 bun install + bun run dev）
cd E:\Coode_learning\DBwork\IndBank
powershell -File scripts\win\dev-frontend.ps1
# → http://localhost:5173
```

后台常驻方式（②的替代，关闭终端不退出）：

```bash
cd /mnt/e/Coode_learning/DBwork/IndBank
pkill -x indbank_api.bin 2>/dev/null
nohup bash scripts/wsl/run-backend.sh > /tmp/indbank-api.log 2>&1 &
tail -f /tmp/indbank-api.log     # Ctrl-C 只退出 tail，不杀后端
```

浏览器访问：

| 入口 | 地址 | 说明 |
|---|---|---|
| 用户端登录 | `http://localhost:5173/login` | 登录后落地 `/portal/accounts` |
| 管理端登录 | `http://localhost:5173/admin/login` | 登录后落地 `/admin/dashboard` |
| 环境自检 | `http://localhost:5173/admin/health` | **仅管理端**；验证 浏览器→Vite→Drogon→MariaDB 全链路 |

## 首次部署（从零开始）

### 1. 数据库（WSL Kali）

```bash
cd /mnt/e/Coode_learning/DBwork/IndBank
bash scripts/wsl/db-reset.sh     # 交互确认 yes；DROP → 重建 indbank → 导入 schema/seed/testdata
```

- `schema.sql` 已同步全部迁移（cp1-5 / cp11），**重建后无需再执行 `database/migrations/`**。
- 应用账号 `bank_app` 仅 DML+EXECUTE 最小权限；若账号不存在，root 创建并授权：

```sql
CREATE USER 'bank_app'@'localhost' IDENTIFIED BY '<自定密码>';
GRANT SELECT,INSERT,UPDATE,DELETE,EXECUTE,SHOW VIEW ON indbank.* TO 'bank_app'@'localhost';
```

### 2. 后端配置与密钥（WSL Kali，均不入版本库）

```bash
cd /mnt/e/Coode_learning/DBwork/IndBank/backend
cp config.example.json config.json
# 编辑 config.json：db_clients[0].passwd 填 bank_app 真实密码

# 字段加密密钥（D2）：缺失时 run-backend.sh 拒启
mkdir -p ~/.config/indbank
printf 'INDBANK_IDCARD_KEY=%s\nINDBANK_BIDX_KEY=%s\n' \
  "$(openssl rand -hex 32)" "$(openssl rand -hex 32)" > ~/.config/indbank/keys.env
```

### 3. 后端产物（Windows，云端构建）

```powershell
# 上传源码 + 云端增量编译（Cloud Studio 工作空间 token 变化时用 -Target 传入新 SSH 目标）
powershell -File scripts\win\sync-backend.ps1 -Rebuild
# 取回产物（强制 sha256 校验）
powershell -File scripts\win\sync-backend.ps1 -Direction pull
```

产物落到 `backend\indbank_api.bin`，随后按「快速启动」②运行。
运行环境兼容性自检：`bash scripts/wsl/verify-on-target.sh backend/indbank_api.bin`。

备用路径：`bash scripts/wsl/dev-backend.sh` 在 Kali 本地编译（产物写 ext4
`~/build/indbank-backend`，需自装工具链），当前主路径为云端构建。

### 4. 前端（Windows）

```powershell
cd E:\Coode_learning\DBwork\IndBank\frontend
bun install
bun run dev
```

## 演示账号

**当前现场库（演示直接使用）：**

| 端 | 账号 | 登录密码 | 交易密码 | 登录入口 |
|---|---|---|---|---|
| 管理端 | `admin` | `Admin@CP12345` | — | `/admin/login` |
| 用户端 | `demo_a` / `demo_b` | `Demo@12345` | `Trade@12345` | `/login` |
| 用户端 | `test_u000001` | `Demo@12345` | `135790` | `/login`（有 BTC 钱包+持仓+钱包申请历史，演示主账号） |
| 用户端 | `test_u000002` | `Demo@12345` | `246801` | `/login`（转账对手方） |

**若执行 `db-reset.sh` 重建数据库**，密码回到 seed 初始值：
`admin` 为 `Admin@12345`（首登强制改密）、demo 用户不变；
`test_u*` 的 TRADE 凭据不在 testdata.sql 内，需登录后在安全中心重新设置。

### 身份证号输入演示（仅格式/校验码测试）

以下号码使用无效行政区划码 `000000`，是**明确无效的测试值**，不会对应已签发的居民身份证；只适用于不校验行政区划的格式与校验码演示，不能通过完整的身份证合法性校验或实名核验：

- `000000199001010018`
- `000000199001010024`
- `000000199001010030`

不要将真实身份证号写入演示数据、日志或版本库。若演示页面要求行政区划也有效，请使用隔离的 mock/test 模式和专用测试夹具，不要使用真实个人证件号码。

## 测试与取证（WSL Kali，需后端运行中）

```bash
# 真机分支测试电池 —— 必须串行执行，勿并行
bash scripts/wsl/cp1-5-battery.sh        # CP1–5：入金/消费/转账/存款/理财
bash scripts/wsl/cp6-9-battery.sh        # CP6–9：外汇/加密/信用卡/统计/管理端
bash scripts/wsl/cp11-crypto-battery.sh  # CP11：选链买卖/钱包审核/K线

# 性能与运维取证
bash scripts/wsl/cp9-perf.sh > docs/cp9-perf-result.txt   # P95 采样
bash scripts/wsl/db-backup.sh                              # 一致性快照备份
bash scripts/wsl/db-restore-drill.sh <备份.sql.gz>         # 恢复演练（独立演练库）
```

电池可重跑：内置夹具复位当日累积状态（限额计数器/入金时间平移/信用卡平账），
不 DELETE 任何历史交易。注意 WSL 内 Clash 代理会劫持 localhost，
脚本已统一 `curl --noproxy "*"`；手工 curl 请照做。

前端检查（Windows，`cd frontend`）：

```powershell
bun run typecheck    # tsc -b
bun run test         # vitest run
```

## 生产构建与同源部署（Windows）

```powershell
powershell -File scripts\win\build-frontend.ps1     # typecheck + test + vite build → frontend\dist
powershell -File scripts\win\deploy-frontend.ps1    # 构建并部署到 WSL ~/deploy/indbank/www
```

部署后在 `backend/config.json` 的 `app` 段加 `"document_root": "<WSL家目录>/deploy/indbank/www"`，
重启后端即可经 `http://localhost:8080` 同源访问，无需常驻 Bun/Node 服务。
已知待办：SPA 深链接刷新 404 回退（见 `docs/环境说明.md`）。

## K线行情采集（Windows，可选）

Kali 侧 OKX/CoinGecko 被 DNS 污染不可达，采集器在 Windows 运行、经 WSL mariadb CLI 写库：

```powershell
python scripts\win\crypto-kline-collector.py --once      # 单次回填 4 周期 × 2 资产
python scripts\win\crypto-kline-collector.py --watch 60  # 每 60s 增量循环
```

后端只读 `crypto_kline` 提供 `/crypto/klines`；K线为行情可视化，非交易依据。

## 目录导航

| 路径 | 内容 |
|---|---|
| `frontend/src/features/` | 前端业务模块（每模块 `api.ts` 集中接口） |
| `backend/` | C++20 Drogon 源码；`config.example.json` 配置模板 |
| `database/` | `schema.sql`（DBML 管线生成，勿手改）/ `seed.sql` / `testdata.sql` / `migrations/` |
| `scripts/win/` | Windows 侧：前端开发/构建/部署、云端同步、K线采集 |
| `scripts/wsl/` | Kali 侧：运行、建库、电池、备份/恢复、环境自检 |
| `docs/` | 接口清单、环境说明、实践记录、测试取证、追踪矩阵 |

约定：金额一律十进制字符串（API/前端状态），运算在后端事务内完成；
统一响应体 `{ code, message, data }`，`code === 0` 成功；资金写接口带幂等键。
