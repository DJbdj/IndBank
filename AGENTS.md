# AGENTS.md — IndBank 项目约束（不可协商）

> 本文件是仓库内工作区规则的实体（此前仅存在于监督者会话注入中，2026-12-06 落盘）。
> Claude Code（监督者小M）与 Antigravity CLI（执行方）改本仓库前必读。
> 违反以下任一条，改动会被整体回退。

## 背景
任务3 网上银行课程设计。前端 TypeScript；后端 C++（Drogon）；数据库 MariaDB。
注意：1. MariaDB 运行在 WSL(kali-linux) 下 2. 每一个组件都要符合文档中的应用设计要求。

## 0. 禁止修改的文件
`.gitattributes`、`.gitignore`、`frontend/package.json`、
`frontend/tsconfig*.json`、`frontend/vite.config.ts`、`backend/CMakeLists.txt`、
`.vscode/*`。需要变更先说明理由，由人工决定。

## 1. 版本事实（不要按你的记忆写代码）
- TypeScript **7.0.2**（不是 5.x）
- Vite **8**、React **19.3.1**
- Ant Design **6.7.0** + @ant-design/icons 6.3.4（**不是 v5**）
- react-router-dom 7.18.5、axios 1.21.1、zustand 5.1.0、
  echarts 6.1.0 + echarts-for-react 3.0.6、Vitest + @testing-library/react 16.3.3
- 后端 C++**20** + Drogon（协程 API）+ CMake
- MariaDB（InnoDB, utf8mb4 / utf8mb4_unicode_ci），库名 `indbank`

## 2. antd v6：禁止使用以下 v5 写法
| ❌ 禁止 | ✅ 必须 |
|---|---|
| `<Space direction="vertical">` | `<Space orientation="vertical">` |
| `<Alert message="...">` | `<Alert title="...">` |
| `<Steps items={[{title, description}]}>` | `items={[{title, content}]}` |
| `<Descriptions labelStyle>` + `<Descriptions.Item>` | `styles={{label:...}}` + `items={[...]}` |
| `<Menu><Menu.Item/></Menu>` | `<Menu items={[...]}/>` |
| `<Empty imageStyle>` | `<Empty styles={{image:...}}>` |
| `size="default"` / `size="middle"` | `size="medium"` |

## 3. TypeScript 约束（tsconfig 已开启，违反即编译失败）
- `erasableSyntaxOnly`：**禁止** `enum`、含运行时代码的 `namespace`、
  **构造函数参数属性**（`constructor(public readonly x: T)`）。
  自定义 Error 必须显式声明字段 + 构造函数体内赋值，参照 `src/services/http.ts` 的 `BizError`。
- `verbatimModuleSyntax`：仅用作类型的导入必须写 `import type { X } from '...'`。
- `noUnusedLocals` / `noUnusedParameters`：不留未使用的导入和参数。
- 路径别名只有 `@/* → ./src/*`。**不要添加 `baseUrl`**（TS 7 已移除该选项，报 TS5102）。
- `vite.config.ts` 里**不要用 `__dirname`**（ESM 下不存在）。
- 若 `bun run typecheck` 报错，**修代码，不要改 tsconfig**。

## 4. 金额与数值（最容易犯、后果最严重）
金额、汇率、利率、基金份额、加密资产数量在接口和状态中**一律使用十进制字符串**
（`import type { Decimal } from '@/types/api'`）。
- ❌ 禁止用 `number` 承载金额，禁止 `parseFloat` 后做加减乘除当作最终结果
- ❌ 禁止用浮点计算结果作为成交依据
- ✅ 展示用 `utils/` 里的格式化函数；运算交给后端
- Python 采集脚本同理：换算用 `decimal.Decimal`，禁止 float 运算出最终值
- 数据库：金额 `DECIMAL(18,2)`，加密数量 `DECIMAL(36,18)`，份额/净值/利率各自独立精度

## 5. 接口约定
- 统一响应体 `{ code, message, data }`，`code === 0` 为成功。
- 前端**只能**通过 `src/services/http.ts` 导出的 `api` 调用后端，
  **禁止**在页面/组件里直接 `import axios`。
- 每个 feature 的接口集中在 `src/features/<模块>/api.ts`。
- 错误码见 `backend/common/ApiResponse.h` 的 `bank::err` 命名空间，新增错误码需同步
  `docs/接口清单.md`。

## 6. 安全与权限
- **前端路由守卫只是 UX，不是权限控制。** 任何数据访问，后端必须同时校验
  「角色权限」和「数据归属」（该资源是否属于当前登录用户）。
- 错误提示必须可理解，**禁止**向页面返回 SQL 语句、密码、内部堆栈、表名。
- 数据库凭据只在 `backend/config.json`（已 gitignore）。**禁止**硬编码，
  **禁止**创建或提交 `config.json`，只允许改 `config.example.json` 的占位值。
- 卡号、证件号等敏感信息在页面上一律**脱敏展示**。
- 资金类写接口必须带幂等键（前端 `api.post(url, body, { idempotent: true })`）。

## 7. 交互状态（每个页面都要有）
- 查询：加载中 / 成功 / **空数据** / 失败，四态齐全，参考
  `src/features/health/pages/HealthPage.tsx`。
- 提交：期间**禁用按钮**；成功有提示，失败给出明确原因。
- 危险操作（转账、兑换、赎回、买卖、挂失、销户）：显示关键内容并**二次确认**。
- 列表：支持分页、筛选、必要排序，保留查询条件。

## 8. 增删改查语义
基础数据可新增/修改/查询/停用。**已发生的资金交易必须保留**，
通过冲正或对应业务操作处理，**不能直接 DELETE**；撤销、停用、关闭一律用状态变更实现。

## 9. 后端约定
- C++20，Drogon 协程 API（`execSqlCoro` / `newTransactionCoro`）。
- 响应统一用 `bank::ok(data)` / `bank::fail(code, message)`。
- 数据库异常：详情只写 `LOG_ERROR`，对外返回通用文案。
- 所有写操作在事务中；资金相关先 `SELECT ... FOR UPDATE` 锁行。
- 编译产物目录是 WSL ext4 的 `~/build/indbank-backend`，**不在** `/mnt/e`。
- 后端 HTTP 响应**只走 setBody，禁止手动 Content-Length**。

## 10. 文件与依赖
- 所有新文件：**LF 换行 + UTF-8 无 BOM**（`.ps1`/`.bat` 例外，用 CRLF）。
  `*.sh`、`*.sql`、`*.cc`、`*.h` 含 CRLF 会直接导致 WSL 侧执行失败。
- **禁止新增任何 npm 依赖**。需要新能力先说明理由。
- 禁止运行 `npm install` / `npm ci`（会污染 `bun.lock`）。包管理器只用 Bun。
- **禁止执行 `git commit`、`git tag`、`git push`**（提交权归用户本人）。

## 11. 已知未验证项（不要假设它们能工作）
- `echarts-for-react@3.0.6` 对 `echarts@6.1.0` 的适配**未验证**。
  统计模块先跑最小 demo；不通就改用 echarts 原生 API 自行封装。
- Debian/Kali 的 drogon 包是否启用协程支持**未验证**。

## 12. 执行环境事实（Windows 宿主 + WSL，2026-12-06 实测）
- 宿主：Windows 11，shell 为 bash（MSYS）；PowerShell 脚本一律 `.ps1` 文件（CRLF），
  不要用内联 `-Command`（`$` 会被 bash 展开）。
- WSL 发行版用 `kali-linux`（默认是 archlinux，别搞错）。
- 宿主 Clash 代理 127.0.0.1:7890：Python `urllib` 会自动走系统代理；
  测试本机服务（localhost）**必须** `curl --noproxy "*"` 绕过。
- **OKX API 对默认 python UA 返回 403**，必须带自定义 User-Agent（如
  `IndBank-PriceCollector/1.0`）；Binance 无此问题。
- K线/价格采集写库路径：Windows python → `wsl -d kali-linux` → `mariadb` CLI
  （mirrored 网络 127.0.0.1:3306）；密码经 `MYSQL_PWD` 环境变量 + `WSLENV=MYSQL_PWD`
  传入，**禁止**出现在命令行或日志。参照 `scripts/win/crypto-kline-collector.py`。
- Kali 侧 MariaDB 启动需用户手动 sudo；后端由 `scripts` 下 run-backend.sh 拉起
  （拷 /tmp 运行，须 `export INDBANK_BIN/INDBANK_CONFIG`）。
- 前端命令：`cd frontend && bun run typecheck`；测试 `bunx vitest run`。

## 13. 协作与验收（委派工作模式）
- 执行方（Antigravity）完成任务后**不得自审宣称完成**；将改动清单、验证命令与输出、
  阻塞项写入任务指定的 report 文件，由监督者独立验收。
- 委派通道：可见窗口 `agy` CLI（`agy-tasks/launch-task*.ps1`，`--mode accept-edits`）。
  ACP（Cherry 智能体服务）通道 2026-12-07 试过，**已否决**：委派是异步黑盒，执行方的
  交互问答发生在其独立会话内，监督者既看不到也插不进，无法履行监督职责。
- 跨会话/跨通道的任务交接一律走 `agy-tasks/*-handoff.md`（含用户澄清答复、设计决策、
  已产出物、待办与验收标准），保证任何执行方接手都不丢上下文。
- 开始前记录 `git rev-parse HEAD` 与 `git status --short` 于 report；结束附 diff 摘要。
- 数据源事实源：`docs/design/schema.dbml`（改表先改 DBML）；接口口径：`docs/接口清单.md`；
  设计决策/坑：`docs/实践记录-*.md`。
