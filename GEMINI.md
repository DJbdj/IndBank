---
description: IndBank 仓库级 Antigravity 持久化记忆（与 AGENTS.md 互补，记录用户决策、现有未提交改动、加密行情随启架构与环境避坑）
---

# IndBank 仓库级 Antigravity 记忆

> 本文件与同目录 `AGENTS.md`（不可协商技术硬约束）配合生效；父目录完整工作区说明见 `../GEMINI.md`。
> 最后更新：2026-12-08（基于 HEAD `878862458d6a0a70ae5c54b8ba16510d5fff1088`）。

## 1. 治理与权限记忆（用户拍板）

- 2026-12-07 起，用户（李逸凡阁下）已**解除 TASK-2 对 `frontend/src/**` 的只读限制**并**取消监督者小M审核**（直接应用改动并自行完成类型检查/单测/构建验证）。
- **不可突破的底线（`AGENTS.md`）**：禁改 §0 受保护文件（`.gitattributes`、`.gitignore`、`frontend/package.json`、`frontend/tsconfig*.json`、`frontend/vite.config.ts`、`backend/CMakeLists.txt`、`.vscode/*`）；禁新增 npm 依赖与 `npm install`（只用 Bun）；禁执行 `git commit`/`git tag`/`git push`；非 `.ps1`/`.bat` 文件一律 **UTF-8 无 BOM + LF**；金额/汇率/数量全程十进制字符串（`Decimal`）。

## 2. 视觉主题与交互规范

- **正式视觉语言**：青柠绿 `#b6f24a` + 深森林墨 `#0f2a1d` + 暖纸底 `#f5f6f0`（已取代旧需求报告中的 `#1F4E79` 深蓝）。
- **Antd v6 主题结构（`frontend/src/styles/antdTheme.ts` + `theme.css`）**：
  - 用户端 `userTheme`：`token.colorPrimary: '#0f2a1d'` 保证高对比度，`components.Button.colorPrimary: '#b6f24a'` + `primaryColor: '#0f2a1d'` 呈现青柠主按钮。
  - 管理端 `adminTheme`：在 `AdminLayout.tsx` 嵌套 `<ConfigProvider theme={adminTheme}>`，深森林墨侧栏 + 紧凑密度 + 210ms 克制动效。
- **涨跌与动效**：涨红 `#e5484d` + `▲` / 跌绿 `#12924f` + `▼`；数字滚动动效最终帧必须精确回写原始字符串；全面支持 `prefers-reduced-motion: reduce`。

## 3. 业务口径备忘

- **CP10 外汇**：牌价“仅当日有效”（`published_at >= CURDATE()`），报价 TTL 60s。
- **CP11 加密**：下单必填交易链 `network`；K 线仅可视化不作为成交依据；`WALLET_CHANGE` 为第 7 类审批。
- **CP12 加密行情**：`crypto_price_ttl = 60` 分钟；前端每 60s 静默轮询 `/crypto/prices`（隐藏暂停、切回即刷）；OKX 主源（自定义 `User-Agent: IndBank-PriceCollector/1.0`，默认 Python UA 返回 403）→ Binance 备源 → 管理员手动发布兜底；CNY 折算经 `v_usd_reference_rate`。

## 4. 现有未提交改动摘要

1. **纯静态前端设计模型**：`docs/design/frontend-prototype/`（12 文件，`file://` 离线可开、四态切换、二次确认、R3 双主题动效）。
2. **正式 React 前端换肤与动效（17 文件）**：
   - 新增：`frontend/src/styles/antdTheme.ts`、`frontend/src/styles/theme.css`。
   - 修改：`main.tsx`、`UserLayout.tsx`、`AdminLayout.tsx`、`LoginPage.tsx`、`RegisterPage.tsx`、`ForcePasswordPage.tsx`、`AmountText.tsx`、`StatusTag.tsx`、`PageState.tsx`、`MiniChart.tsx`、`KlinePanel.tsx`、`AccountListPage.tsx`、`AdminDashboardPage.tsx`、`CryptoPage.tsx`、`CreditCardPage.tsx`。
   - 已通过：`bun run typecheck`（0 错）、`bunx vitest run`（15/15 文件，66/66 通过）、`bun run build`（Vite 8，812ms）。
3. **加密货币报价随后端生命周期采集（6 文件，替代 Windows 计划任务）**：
   - 修改：`scripts/win/crypto-price-collector.py`、`scripts/wsl/run-backend.sh`、`scripts/wsl/dev-backend.sh`、`docs/实践记录-CP12.md`、`docs/接口清单.md`、`README.md`。
   - 机制：`run-backend.sh` / `dev-backend.sh` 在 `exec` 后端前以 `--loop 3600 --config "$CFG" --watch-pid "$$" --initial-delay 2 --log-file scripts/win/logs/price.log` 拉起采集器；WSL 原生调用 `mariadb` 并走代理访问 OKX/Binance（兼顾 Windows 兼容）；启动首采一次、在线每小时刷新一次（失败 60s/300s 退避重试）；通过 Linux `PR_SET_PDEATHSIG` + PID 监控随后端退出自动终止。
   - 环境变量：`INDBANK_CRYPTO_PRICE_COLLECTOR=0` 关闭、`INDBANK_CRYPTO_PRICE_INTERVAL` 调整秒数、`INDBANK_CRYPTO_PRICE_LOG` 覆盖日志路径。
   - 已通过：`bash -n`、Python 编译、WSL `exec` 生命周期实测（首采入库 + 退出零残留）、Windows `--selftest`。
4. **既有改动**：`AGENTS.md`（+5 行，会话前已存在）。

## 5. 环境与排障备忘

- WSL 必须显式指定 `-d kali-linux`（默认是 `archlinux`）；MariaDB 需手动 `sudo systemctl start mariadb`。
- 后端二进制 `backend/indbank_api.bin` 为云端静态构建产物（`scripts/win/sync-backend.ps1`），Kali 无 CMake；Drogon `HttpClient` 不走 HTTP 代理，故中行外汇在 C++ 采集、加密价格由 WSL Python 经 Clash 代理（`127.0.0.1:7890`）采集。
- 本机 HTTP 调试必须 `curl --noproxy "*"`；PowerShell 5.1 不支持 `&&`/`||`，且传复杂引号给原生进程易被剥离，优先写脚本文件执行。
