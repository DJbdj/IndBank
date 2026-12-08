# IndBank 前端设计模型（静态 HTML/CSS 原型）

> **用途**：IndBank 网上银行 TASK-2 前端 redesign 设计模型，供需求评审、界面设计定稿与课程报告使用。本目录为纯静态 HTML/CSS（含少量内联原生 JS 用于交互演示），**不依赖构建工具、npm/pip 包或任何 CDN 外链，离线 `file://` 直接可开**，不进入生产代码构建。

## 1. 文件清单与离线预览方式

在本地文件管理器中直接双击 `index.html`（或用 Chrome / Edge 打开 `file:///.../docs/design/frontend-prototype/index.html`），即可从目录页跳转到全部 9 个业务页面。

| 文件 | 端别 | 一句话说明 |
|---|---|---|
| `index.html` | 导航 | 原型总览目录页，提供 9 页入口卡片、色板速览与离线演示说明 |
| `styles.css` | 共享 | 全套设计系统单一事实源（design tokens、260+ 组件类、管理端沉稳变体、桌面适配） |
| `user-login.html` | 用户端 | U-01 个人用户登录，左右分屏、即时校验、连续失败锁定态、双端切换入口 |
| `user-overview.html` | 用户端 | U-03/U-07 账户总览，6 分块总资产堆叠条、金额隐藏、多币种账户表（JPY 0 位/挂失态）与中行折算口径 |
| `user-transfer.html` | 用户端 | U-13/U-14 行内同币种转账，收款人脱敏校验、限额余量、二次确认弹窗与电子回单快照 |
| `user-forex.html` | 用户端 | U-33~U-35 外汇兑换（全 P0），中行当日有效牌价（CP10）、购汇/结汇双价、60 秒报价倒计时与兑换记录 |
| `user-crypto.html` | 用户端 | U-36~U-39 加密行情与交易（P1），OKX/Binance 源标识、60m TTL 降级、涨红跌绿 ▲▼ K 线、选链买卖、8 位持仓与演示钱包 |
| `user-cards.html` | 用户端 | U-10/11 借记卡与 U-30~32/46 信用卡，脱敏卡面、完整卡号验密查看、即时挂失、额度守恒与账单还款 |
| `admin-login.html` | 管理端 | A-01 银行工作人员独立登录入口，双端 Cookie 隔离与普通用户越权 40301 拒绝态 |
| `admin-dashboard.html` | 管理端 | A-02 运营看板，高密度 KPI、健康/异常横幅、近 14 日双轴图/表切换、交易分类汇总与只读审计动态 |
| `admin-approvals.html` | 管理端 | A-05/A-06 通用审批中心，7 类业务筛选、左列表右详情联动、信用卡核额、驳回理由必填与 40901 防重审 |
| `README.md` | 文档 | 本设计说明（页面→FR 映射、视觉语言对比与修订记录） |

### 原型演示控制条说明

每个业务页面右上角均附有**虚线边框「PROTOTYPE · 原型控制」浮窗**（明确区分于产品界面，可点击「收起」折叠）：
- **查询态**：一键切换 `成功（ready）` / `加载（loading）` / `空（empty）` / `失败（error）`，覆盖 NFR-UX-05 四态验收。
- **业务旗标**：按页面场景支持切换「收款人校验通过 / 不存在」「牌价当日有效 / 非当日过期」「加密行情 60m 内有效 / 已过期」「金额显示 / 隐藏」「看板健康 / 异常告警」。
- **提交模拟**：点击转账、兑换、买卖、挂失、还款、审核通过/驳回按钮弹出 `<dialog>` 二次确认框，支持模拟「提交中禁用防重点击」及「成功 / 业务错误码失败（40003/40004/40005/40101/40301/40901）」。

---

## 2. 页面 → FR 追踪映射表

页面归并遵循《需求分析报告》§9.3「可拆分子组件，但不得缺少主要功能入口」，需求编号与接口口径对齐 `docs/追踪矩阵.md` 与 `docs/接口清单.md`。

| 原型页面 | 主页面 ID | 合并/关联 ID | 关联 FR 编号 | 关键业务规则与口径 | 对应接口 | 只读参照（React） |
|---|---|---|---|---|---|---|
| `user-login.html` | U-01 | U-02 注册入口 | `FR-AUTH-01/02/04/08` | 连续失败 5 次锁 15 分钟；空闲 30m/绝对 12h；双端会话隔离 `indbank_sid` | `POST /auth/login` | `auth/pages/LoginPage.tsx` |
| `user-overview.html` | U-03 | U-07 列表、U-09 详情、U-08/U-43 入口 | `FR-STAT-05/09`、`FR-ACCT-03/04/09/10`、`FR-TXN-05` | 外币按当日中行现汇卖出价折 CNY（BR-GEN-13）；加密单独标识「模拟」；JPY 0 位小数 | `GET /stats/assets`、`GET /accounts`、`GET /transactions`、`GET /fx/rates` | `accounts/pages/AccountListPage.tsx` |
| `user-transfer.html` | U-13 | U-14 回单、U-15 收款人、U-47 限额 | `FR-TXN-01/02/03/08/09/10`、`FR-LIM-01/02` | 同币种正常账户、7 项校验链（BR-TXN-01）、手续费 0、幂等键 24h、电子回单快照 | `POST /transfers/validate-recipient`、`POST /transfers`、`GET /limits` | `transfers/pages/TransferPage.tsx` |
| `user-forex.html` | U-34 | U-33 牌价、U-35 兑换记录 | `FR-FX-01~06/11/12`（全 P0） | 购汇现汇卖出价/结汇现汇买入价；**当日有效**（CP10 偏差口径）；60s 报价后端再校验；JPY 0 位与舍入差额留痕 | `GET /fx/rates`、`POST /fx/quotes`、`POST /fx/orders`、`GET /fx/orders` | `forex/pages/ForexPage.tsx` |
| `user-crypto.html` | U-36+U-37 | U-38 持仓、U-39 钱包 | `FR-CR-01~06/09/10/11`（全 P1） | OKX 主源/Binance 备源/manual；**60m TTL + 60s 刷新**（CP12）；中行折算价换算（D5）；涨红跌绿 ▲▼；K 线非交易依据；选链必填（CP11）；8 位数量；浮动与已实现收益分列 | `GET /crypto/prices`、`GET /crypto/klines`、`GET /crypto/networks`、`POST /crypto/orders`、`GET /crypto/positions`、`GET /crypto/wallets` | `crypto/pages/CryptoPage.tsx` |
| `user-cards.html` | U-10+U-30 | U-11 挂失解挂、U-29/31/32/46 | `FR-ACCT-05/06/08/10`、`FR-CARD-01/02/03/06/07/08/10` | 卡号脱敏、完整号验密查看（`SENSITIVE_VIEW`）；挂失即时生效（禁转出允转入）、解挂走审核；信用卡无 LOST；额度守恒；账单日 5 日/还款日 25 日 | `GET /cards`、`POST /cards/{id}/loss`、`POST /cards/{id}/unloss`、`POST /cards/{publicId}/reveal`、`GET /credit-cards`、`POST /credit-card-payments` | `cards/pages/CardsPage.tsx`、`credit-cards/pages/CreditCardPage.tsx` |
| `admin-login.html` | A-01 | — | `FR-AUTH-03/08`、`FR-SYS-01` | 管理端独立入口 `indbank_admin_sid`；普通用户返回 40301；首登强制改密 | `POST /admin/auth/login` | `auth/pages/LoginPage.tsx` |
| `admin-dashboard.html` | A-02 | A-21 统计、A-18 任务、A-19 日志、A-15 行情 | `FR-ADM-09/06/07`、`FR-STAT-07/08/09` | 全行 KPI + 异常提示 + 14 日双轴图/表切换（坐标轴归零）+ 只读审计；严禁直接改余额或删流水 | `GET /admin/stats`、`GET /admin/approvals`、`GET /admin/batch-jobs`、`GET /admin/audit-logs` | `admin/pages/AdminDashboardPage.tsx` |
| `admin-approvals.html` | A-05 | A-06 详情 | `FR-ADM-02`、`FR-ACCT-02/06/07/08`、`FR-CARD-02` | 7 类业务统一审批（含 CP11 `WALLET_CHANGE`）；审批记录 1:1 不可重审（40901）；驳回必填理由；信用卡核额 5,000–50,000；审核期原状态不变 | `GET /admin/approvals`、`GET /admin/approvals/{id}`、`POST /admin/approvals/{id}/approve`、`POST /admin/approvals/{id}/reject` | `admin/pages/ReviewWorkbenchPage.tsx` |

---

## 3. 视觉语言说明与相对现状（antd 6 默认观感）的差异

### 3.1 设计系统构成（`styles.css`）

1. **色板（青柠绿 + 深森林墨，用户两轮确认拍板）**
   - **品牌主色**：亮青柠 `--lime: #B6F24A`（主操作按钮、激活高亮、焦点提示）与深森林墨 `--forest: #0F2A1D`（正文墨色、深色资产卡片、管理端侧栏），暖白纸底 `--paper: #F5F6F0` 与纯白表面 `--surface: #FFFFFF` 降低金融长时间阅读的刺眼感。
   - **数据辅色**：薄荷青 `#2ED3B7`、暖橙 `#FF8A3D`、天空蓝 `#5BB8F5`、暖沙黄 `#F2C94C` 仅用于资产构成与图表分块。
   - **语义色与品牌色解耦**：行情涨跌采用国内惯例**红涨绿跌**（`--up: #E5484D` 配 `▲` / `--down: #12924F` 配 `▼`），跌绿明显更深更冷且与品牌青柠绿严格分离；表单校验与风险操作警示统一使用 `--danger: #D23B3B`。
2. **字体阶梯与等宽数字**
   - 中文无衬线体系（HarmonyOS Sans SC / PingFang SC / Microsoft YaHei UI），金额与数字使用系统自带等宽数字字体 `--font-num`（Bahnschrift / DIN Alternate + `font-variant-numeric: tabular-nums`），保障多行账单与牌价的小数点纵向对齐，且无外部字体加载依赖。
   - 字号刻度 `12 / 13 / 14 / 16 / 20 / 24 / 32 / 48px`，总资产数字 `52px` 突出核心价值。
3. **间距、圆角与密度**
   - 4px 基数间距刻度（`4 / 8 / 12 / 16 / 24 / 32 / 48 / 64px`）。
   - 用户端采用 `24px` 卡片大圆角与 `999px` 胶囊按钮、表格行高 `56px`，传达 Wise / ZA Bank 式的轻盈灵动；管理端通过 `body.admin` 切换「沉稳变体」：深森林墨侧栏、`16px` 卡片圆角、`44px` 表格行高与 `40px` 紧凑输入控件，鲜艳青柠绿克制用于状态计数与核心操作。
4. **桌面端视口策略**
   - 主设计视口 `1280–1440px`，通过 `@media (max-width: 1240px)` 与 `1100px` 两个桌面降级断点保证 `1024px` 以上不重叠、无溢出。
5. **双主题适配动效系统（纯 CSS + 零依赖原生 JS）**
   - **用户端（灵动微弹）**：`cubic-bezier(0.22, 1, 0.36, 1)` + 轻微弹性曲线，`16px` 阶梯交错入场、精度安全数字计数（结束强制写回原十进制字符串）、资产堆叠条与额度条平滑展开、正常借记卡悬停斜向微光泽（挂失卡失活禁止扫光）、回单勾线 SVG 描边、K 线蜡烛交错生长与周期重播、60 秒报价倒计时跳秒及 ≤10 秒预警脉动。
   - **管理端（沉稳高效）**：`body.admin` / `body.admin-auth` 覆写为短促无弹跳曲线（`120–380ms`、`8px` 低位移），覆盖 KPI 快速计数、14 日双轴柱线 SVG 描边、审批详情丝滑切换与表单空值克制微震。
   - **无障碍与评审支持**：全部 CSS 与 JS 动效严格遵守 `prefers-reduced-motion: reduce`；每页右上角「原型控制条」提供「重播动效」按钮。

### 3.2 相对现有 React（antd 6 默认观感）的核心改进

| 维度 | 现状（antd 6 默认样式） | 本次 Redesign 设计模型 | 设计理由 |
|---|---|---|---|
| 视觉气质 | 通用蓝白后台风（`#1a4b8c` / `#f0f2f5`），用户端与管理端区分弱 | 用户端暖白+青柠绿+深森林墨（灵动鲜艳）；管理端深色侧栏沉稳变体 | 让个人金融具备现代数字银行辨识度，同时保持管理端审慎高密度 |
| 导航信息架构 | 用户端 16 项单层扁平菜单，扫描成本高 | 6 组可折叠分组侧栏（总览/转账与支付/账户与卡/投资/外汇与加密/安全与设置），未实现项置灰标注 | 核心功能 ≤3 次点击可达（UX-01），同时完整表达系统全貌边界 |
| 核心数据表达 | 基础 `Statistic` 与 `Table` 堆砌，资产结构缺乏一眼对比 | 深森林墨总资产卡 + 6 分块比例堆叠条 + 隐藏金额开关 + 视觉银行卡面 + 额度进度条 | 提升总资产与额度守恒的即时可读性，同时严守十进制字符串与右对齐规范 |
| 关键流程体验 | 表单与提示偏平铺，审批弹窗遮挡队列 | 转账/兑换内置步骤条、60 秒倒计时胶囊与电子回单；审批中心采用左列表+右吸顶详情分屏 | 减少弹窗来回切换，强化资金操作前核对与审批吞吐效率 |
| 四态与降级演示 | 依赖后端接口触发，静态评审难复现边界态 | 每页内置原生 JS「原型控制条」，离线一键演示加载/空/失败、牌价非当日、行情过期与 40901/40301 | 便于评审现场逐项对照组件级 12 项验收清单走查 |

---

## 4. 跨页数据一致性说明

原型各页的静态示意数据保持账务与流程联动，便于连贯走查：
- 当前演示用户：`test_u000001`（`李*凡`），默认人民币户 `6222 **** **** 1001` 可用余额 `1,009,885.00 CNY`，外币户 USD `8,620.55` / JPY `152,300`（0 位小数）/ HKD `3,200.00`（已挂失）。
- 总资产精确汇总：`1,009,885.00 + 67,712.27（外币按 670.75/4.6876/85.96 折算） + 100,000.00（定期） + 50,000.00（理财） + 32,418.66（基金） + 26,454.29（BTC 16,133.56 + ETH 10,320.73） = 1,286,470.22 CNY`。
- 跨端审批联动：用户端 `user-overview.html` 与 `user-cards.html` 中处于 `LOST（解挂审核中）` 的 HKD 卡 `6222 **** **** 1005`，在管理端 `admin-approvals.html` 队列首行对应待审核单 `APV2026120700000019`。

---

## 5. 修订记录

| 轮次 | 日期 | 反馈来源 | 改动摘要 |
|---|---|---|---|
| R1 | 2026-12-07 | 用户两轮澄清答复（A1–A5、B1–B3） | 确立青柠绿+深森林墨视觉语言、9 页范围、内联原生 JS 四态/二次确认、可折叠分组置灰侧栏、1280–1440 桌面端、涨红跌绿 ▲▼、管理端沉稳变体；完成 `styles.css` 与 `user-overview.html`。 |
| R2 | 2026-12-07 | 续跑补齐（按 `brief-task2.md` / `handoff-task2.md` / `handoff-task2-context.md`） | 复用 `styles.css` 补全剩余 5 个用户端页面、3 个管理端页面、`index.html` 与 `README.md`，对齐 CP10 外汇当日有效、CP11 选链/K 线/钱包审核、CP12 60m TTL/源标识口径与跨页数值一致性。 |
| R3 | 2026-12-07 | 用户确认动效计划（`/plan` 主题适配动效） | 在 `styles.css` 增量扩展双主题动效系统（用户端灵动微弹 vs 管理端沉稳高效），为全部 10 页落地交错入场、十进制精度安全计数、SVG 柱线/K 线/回单描边、银行卡微光泽、倒计时跳秒与「重播动效」控制，完整覆盖 `prefers-reduced-motion`。 |
