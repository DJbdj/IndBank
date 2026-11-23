# 逻辑结构设计：关系模式、规范化检验与冗余说明

> 需求基线：《需求分析报告》V1.2 §7.1（实体）、§7.2（关系）、§7.4（完整性）、§7.5（精度）、§7.8（3NF 与冗余要求）、§13.1（状态）、§13.2（编号）。
> 事实源：`docs/design/schema.dbml` → `database/schema.sql`（55 表，已 MariaDB 11.8.6 真机重建验证）。本文关系模式清单与 DDL 逐字段同源。

## 1 E-R 图向关系模式的转换规则

概念结构（E-R）按以下规则转换为关系模式，转换结果即第 5 节清单：

- **1:1 联系**：外键置于任一方并加唯一约束。本系统采用「子表持外键＋UNIQUE」：
  - 账户—借记卡：`bank_card.account_id` UNIQUE（一账户一卡，§7.2）。
  - 用户—资料：`user_profile.user_id` 既是主键又是外键（1:1，资料独立成表便于非关键信息维护）。
  - 信用卡申请—信用卡：`credit_card.application_id` UNIQUE（申请通过后才建卡，§7.2）。
  - 理财订单—持仓：`wealth_position.order_id` UNIQUE（一单一持仓）。
  - 外汇报价—订单：`fx_order.quote_id` UNIQUE（一次报价最多成交一次，1:0..1，§7.2）。
- **1:N 联系**：N 方持外键指向 1 方。如 `bank_account.user_id→user`、`account_flow.account_id→bank_account`、`credit_card_bill.card_id→credit_card`、`fund_nav.fund_id→fund`。
- **M:N 联系**：独立关联表，持双方外键＋联合唯一。用户—角色经 `user_role(user_id, role_id)` UNIQUE 实现 RBAC（§3.1），避免在 user 表冗余角色属性。
- **成交快照**：合同/订单保存成交时的利率、净值、汇率、期限等快照字段（见第 4 节冗余说明），使历史单据不随基础数据变更而改变（BR-DEP-06、BR-WM-05、BR-FUND-03、BR-FX-04）。

## 2 规范化检验方法

采用关系规范化理论逐域检验。判据：

- **1NF**：所有属性原子化，无重复组。本系统金额/数量用 DECIMAL 标量，状态用单值代码，多值关系（用户-角色、交易-流水）拆独立表，满足 1NF。
- **2NF**：满足 1NF，且每个非主属性完全函数依赖于候选键（消除部分依赖）。复合键表（如 `fund_nav` 唯一键 `(fund_id, nav_date)`、`user_role` `(user_id, role_id)`）的非主属性均依赖完整复合键，无部分依赖。
- **3NF**：满足 2NF，且每个非主属性不传递依赖于候选键（消除传递依赖）。下文逐域论证。

## 3 各域函数依赖与 3NF 论证

**用户与安全域**。`user` 候选键 `user_id`（`username`/`phone`/`id_card_bidx` 为唯一候选键）。`real_name`、`status`、`must_change_password` 等非主属性直接完全依赖于 `user_id`，无传递依赖。三处规范化处理消除潜在传递依赖：
- 密码哈希不存 `user`，按凭据类型（LOGIN/TRADE）落 `security_credential`，避免 `user→credential_hash` 的传递依赖与多凭据重复组；
- 角色经 `user_role` 关联 `role`，避免 `user→role_name` 传递依赖；
- 手机号为登录标识（DI-03 唯一）置于 `user`，资料表只存非关键信息。
`security_credential` 键 `credential_id`，唯一 `(user_id, credential_type)`，`credential_hash`/`fail_count`/`lock_until` 直接依赖该复合唯一键。`user_session`/`login_log`/`audit_log`/`privacy_consent` 均以代理主键为键，属性直接依赖。→ 全域 3NF。

**账户与卡域**。`bank_account` 键 `account_id`，`account_no`/`public_id` 唯一。`user_id`/`currency_code`/`status`/`opened_at` 直接依赖；`balance`/`frozen_amount` 为受控冗余（第 4 节）；`active_marker`/`default_marker` 中 `active_marker` 是 `status` 的 STORED 生成列（`IF(status='ACTIVE',1,NULL)`），由 DB 自动派生维护，属受控派生属性而非传递依赖违规。`bank_card` 键 `card_id`，`account_id` UNIQUE。`user_limit` 唯一 `(user_id, txn_type)`，限额属性完全依赖复合键；`used_amount` 冗余。`limit_config` 键 `txn_type`。→ 3NF（冗余单列说明）。

**资金交易域**。`transaction` 键 `txn_id`，`txn_no`/`public_id` 唯一；`amount`/`currency_code`/`status`/`txn_type` 直接依赖。`biz_order_no` 为松散业务单号引用（权威链接在各订单表的 `txn_id` 外键），`counterparty_snapshot` 为成交对手方快照（BR-TXN-06，业务必需）。`account_flow` 键 `flow_id`，`balance_after` 为记账时点余额（流水固有属性，非冗余）。`idempotency_key` 唯一 `(user_id, api_path, idem_key)`。→ 3NF。

**存款/理财/基金域**。`deposit_contract` 键 `contract_id`；`annual_rate_snapshot`/`term_months_snapshot` 是成交时冻结值，语义上依赖「合同成交事实」而非产品当前值，故为直接依赖，不构成 `contract→product→rate` 的传递依赖（快照模式的关键论证）。`deposit_product`/`wealth_product`/`fund` 为基础数据，属性直接依赖各自键。`fund_nav` 唯一 `(fund_id, nav_date)`，`unit_nav` 完全依赖复合键。`fund_position` 唯一 `(user_id, fund_id)`，`units`/`avg_cost` 冗余。订单表（`wealth_order`/`fund_order`）保存净值/收益率快照，同理为直接依赖。→ 3NF。

**信用卡域**。`credit_card` 键 `card_id`，`application_id` UNIQUE，`used_limit` 冗余。`credit_card_bill` 键 `bill_id`，唯一 `(card_id, bill_period)`，`unpaid_amount = bill_amount − paid_amount` 冗余。`bill_item` 唯一 `(bill_id, txn_id)`，`merchant_name_snapshot` 为快照。`repayment` 键 `repayment_id`。→ 3NF（冗余单列说明）。

**外汇/加密货币域**。`fx_rate_batch` 唯一 `(source_type, published_at)`；`fx_rate_item` 唯一 `(batch_id, currency_code)`，源值与归一化值（`norm_*`）并存以满足 DI-10「保存来源单位与归一化价格」，归一化值由源值/quote_unit 派生（受控派生）。`fx_quote`/`fx_order` 保存汇率快照。`crypto_price` 唯一 `(source, symbol, market_ts)`；`crypto_position` 唯一 `(user_id, asset_id)`，`quantity`/`avg_cost`/`realized_income` 冗余。→ 3NF。

**管理与任务域**。`approval_record` 唯一 `(biz_type, biz_id)`（申请:审核 1:1）；`batch_job` 唯一 `(job_type, biz_date)`（业务日期幂等）；`batch_job_log` 唯一 `(job_id, object_type, object_id)`；`workday_calendar` 键 `cal_date`；`system_config` 键 `config_key`。属性均直接依赖键。→ 3NF。

**结论**：55 个关系模式的主要结构均满足第三范式；仅存在第 4 节所列受控冗余字段，均为性能与并发控制必需，并配有同事务维护与核对机制，符合 §7.8「必要冗余须说明理由与一致性维护方式」的要求。

## 4 受控冗余字段例外清单（D6）与一致性维护

下列冗余字段可由基础数据推导，逻辑上不破坏 3NF；为满足实时判定与并发性能而保留，属受控反规范化：

| 表.字段 | 推导来源 | 设置理由 | 一致性维护 |
|---|---|---|---|
| bank_account.balance | account_flow 净额累计 | 避免每次聚合数十万流水；支撑锁行并发扣款 | 资金同事务更新＋`v_account_balance_check` 核对（diff 恒 0） |
| bank_account.frozen_amount | 冻结/解冻业务 | 可用余额=余额−冻结实时计算（BR-GEN-09） | 同事务更新 |
| credit_card.used_limit | 消费/还款累计 | 可用额度实时判定（BR-CARD-05） | 同事务更新 |
| credit_card_bill.unpaid_amount | bill_amount−paid_amount | 还款校验与账单状态判定 | 同事务更新 |
| fund_position.units / avg_cost | fund_order 累计 | 持仓展示与赎回校验；移动加权成本 | 成交同事务重算 |
| crypto_position.quantity / avg_cost / realized_income | crypto_order 累计 | 持仓/收益实时展示（BR-CR-04） | 成交同事务重算 |
| wealth_position.principal | wealth_order | 持仓展示 | 同事务 |
| user_limit.used_amount | 当日成功交易累计 | 限额并发原子校验（D9） | 原子 UPDATE＋每日 00:00 重置 |

维护总则：所有资金变动在同一数据库事务内完成余额、流水、订单状态更新（BR-GEN-03）；账户并发按固定顺序加锁、死锁重试≤3 次（BR-GEN-12）；提供 `v_account_balance_check` 视图与批量核对任务校验「余额=期初+收入−支出」（§7.4）。

## 5 状态机与编号规则的落地

- **状态**：统一 `VARCHAR(20)` 英文代码（DI-17），取值以 CHECK 约束枚举（§13.1 共 16 类对象状态机）；合法迁移由服务层状态机校验，非法迁移拒绝（BR-GEN-08）；账户状态变更由触发器 `trg_account_status_log` 自动留痕（D8）。
- **业务编号**：格式「前缀+yyyyMMdd+序列」（§13.2 共 12 类），序列由 MariaDB SEQUENCE 提供并发安全取号，单条 INSERT 落完整编号（避免占位符并发撞唯一键）；编号仅用于回单展示与对账。
- **对外标识**：API 资源标识用 `public_id`（UUID），内部 BIGINT 主键不对外暴露，满足 BR-GEN-10「不可猜测」（D4）。
- **条件唯一（D1）**：MariaDB 无部分唯一索引，「同用户同币种最多一个正常账户」用 STORED 生成列 `active_marker`＋`UNIQUE(user_id, currency_code, active_marker)` 实现；销户置 NULL（唯一索引允许多 NULL），支持销户后再开户。待审核唯一性同法（`pending_marker`）。跨表「正常或待审核互斥」由服务层在提交申请与审核通过时复查（DB 唯一索引仅管单表）。
- **证件加密与唯一（D2）**：身份证号 AES-GCM 密文存 `id_card_cipher`（varbinary），另存 HMAC-SHA256 盲索引 `id_card_bidx`（char(64) UNIQUE）支撑唯一查重，兼顾加密存储与唯一约束（§7.6、§7.4）。## 附录：55 表关系模式清单（与 schema.dbml / schema.sql 同源）

> 键标记：PK 主键 · FK 外键 · UK 唯一 · NN 非空。类型为 MariaDB 物理类型（含精度）。


### 用户与安全域


**表 `user`** — 普通用户与管理员账号（7.1 user）；密码哈希不存本表，规范化后统一落 security_credential（第5章转换说明）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| user_id | bigint | PK | DI-01 不对外暴露 |
| public_id | char(36) | UK/NN | UUID 对外标识（D4） |
| username | varchar(32) | UK/NN | DI-02 4-20位字母数字下划线 |
| real_name | varchar(32) | NN | 实名；页面脱敏展示 |
| id_card_cipher | varbinary(512) | NN | DI-04 密文 AES-GCM 密钥环境变量（D2） |
| id_card_bidx | char(64) | UK/NN | HMAC-SHA256 盲索引 支撑唯一约束（D2） |
| phone | char(11) | UK/NN | DI-03 登录标识故置于 user（7.1 关键属性非穷尽） |
| status | varchar(20) | NN | ACTIVE/DISABLED/LOCKED（13.1） |
| must_change_password | tinyint(1) | NN | 管理员首登强制改密（表7-12） |
| last_login_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `role`** — RBAC 角色定义（7.1 role）；角色在服务端判定（3.1）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| role_id | bigint | PK |  |
| role_code | varchar(32) | UK/NN | USER/ADMIN（3.1 RBAC） |
| role_name | varchar(64) | NN |  |
| status | varchar(20) | NN |  |
| created_at | datetime(3) | NN |  |

**表 `user_role`** — 用户-角色分配（7.1 user_role）；管理员默认不办理个人业务（2.3 角色边界）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| role_id | bigint | FK/NN | role.role_id |
| assigned_at | datetime(3) | NN |  |

**表 `user_profile`** — 非关键个人资料（7.1 user_profile）；手机号为登录标识上移至 user；实名信息变更走审核（FR-PROF-03 + approval_record）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| user_id | bigint | FK/PK | 1:1 于 user → user.user_id |
| email | varchar(64) |  |  |
| address | varchar(128) |  |  |
| occupation | varchar(32) |  |  |
| updated_at | datetime(3) | NN |  |

**表 `security_credential`** — 凭据与失败锁定（7.1 security_credential）；不存明文或可逆密文（7.6）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| credential_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| credential_type | varchar(20) | NN | LOGIN/TRADE 登录密码/交易密码 |
| credential_hash | varchar(255) | NN | DI-05 Argon2id 或 bcrypt（D12 方案报告给出 实测B3） |
| fail_count | int | NN | 连续失败次数 |
| lock_until | datetime(3) |  | 登录5次锁15分钟；交易密码5次锁30分钟（表7-11） |
| updated_at | datetime(3) | NN |  |

**表 `privacy_consent`** — 隐私条款确认留痕（7.1 privacy_consent，FR-PROF-05）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| consent_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| policy_version | varchar(16) | NN | 条款版本（U-44） |
| consented_at | datetime(3) | NN |  |
| ip_address | varchar(45) |  |  |

**表 `user_session`** — 登录会话（7.1 user_session）；超时与失效由参数驱动

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| session_id | bigint | PK |  |
| public_id | char(36) | UK/NN | 会话管理页撤销用（U-05） |
| user_id | bigint | FK/NN | user.user_id |
| endpoint | varchar(10) | NN | USER/ADMIN 双端会话隔离（DF-27） |
| token_hash | char(64) | UK/NN | 令牌SHA-256；明文不入URL/日志（10.3） |
| ip_address | varchar(45) |  |  |
| user_agent | varchar(255) |  |  |
| last_active_at | datetime(3) | NN |  |
| expires_at | datetime(3) | NN | 空闲30分钟/绝对12小时（表7-11） |
| revoked_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |

**表 `login_log`** — 登录成功/失败记录（7.1 login_log）；保留≥1年（7.7）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| log_id | bigint | PK |  |
| user_id | bigint | FK | 用户名不存在时为空 → user.user_id |
| username_attempt | varchar(32) | NN |  |
| login_type | varchar(10) | NN | USER/ADMIN（DF-01/DF-26） |
| ip_address | varchar(45) | NN |  |
| device_info | varchar(255) |  |  |
| result | varchar(20) | NN | SUCCESS/FAILED |
| fail_reason | varchar(128) |  |  |
| created_at | datetime(3) | NN |  |

**表 `audit_log`** — 关键操作审计（7.1 audit_log，D7 存储）；只写不改；不含密码/令牌/完整敏感信息（7.6）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| log_id | bigint | PK |  |
| operator_id | bigint | FK | 系统批量任务时为空 → user.user_id |
| operator_role | varchar(32) |  |  |
| action_type | varchar(32) | NN | 登录/资金/审核/基础数据/批量/冲正等（BR-GEN-07） |
| object_type | varchar(32) | NN |  |
| object_id | varchar(64) |  |  |
| before_value | text |  | 修改前后值（FR-ADM-07） |
| after_value | text |  |  |
| request_id | char(36) |  | 10.2 requestId 日志追踪 |
| ip_address | varchar(45) |  |  |
| result | varchar(20) | NN | SUCCESS/FAILED |
| created_at | datetime(3) | NN |  |

### 账户与卡域


**表 `currency`** — 币种与精度维表（7.1 currency）；表可容纳45币种 系统开放6种

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| currency_code | char(3) | PK | DI-08 ISO4217；seed CNY/USD/EUR/JPY/GBP/HKD |
| currency_name_cn | varchar(32) | NN |  |
| currency_name_en | varchar(32) |  | 英文名我方维护（预研：源不提供） |
| decimal_places | tinyint | NN | JPY=0 其余=2（DI-09） |
| is_active | tinyint(1) | NN | 开放兑换子集控制（预研） |
| sort_order | int | NN |  |
| created_at | datetime(3) | NN |  |

**表 `bank_account`** — 活期账户（7.1 bank_account）；审核通过后创建 初始ACTIVE（BR-ACC-01）；销户保留历史（7.7）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| account_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| account_no | char(16) | UK/NN | DI-06 前4位机构码+12位序列 |
| user_id | bigint | FK/NN | user.user_id |
| currency_code | char(3) | FK/NN | currency.currency_code |
| balance | decimal(18 |  |  |
| frozen_amount | decimal(18 |  |  |
| status | varchar(20) | NN | ACTIVE/FROZEN/LOST/CLOSED（13.1）；迁移受BR-ACC-02状态机 |
| active_marker | tinyint |  | D1/M3：STORED 生成列 IF(status=ACTIVE,1,NULL)，DB 自动同步唯一性 |
| account_alias | varchar(32) |  | BR-ACC-06 仅本人可见 |
| default_marker | tinyint |  | D1同款NULL技巧：默认账户=1 其余NULL（BR-ACC-06） |
| opened_at | datetime(3) | NN |  |
| closed_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `bank_card`** — 借记卡（7.1 bank_card）；开户审核通过随账户创建

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| card_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| card_no | char(19) | UK/NN | DI-07 Luhn校验；展示脱敏 |
| account_id | bigint | FK/UK/NN | 1:1 于账户（7.2） → bank_account.account_id |
| status | varchar(20) | NN | ACTIVE/LOST/FROZEN/CLOSED（13.1）；挂失即时生效与账户联动（BR-ACC-03） |
| issued_at | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `account_application`** — 开户审核流程（7.1 account_application）；同用户同币种最多一个待审核（BR-ACC-01）；通过后建户建卡；M2：与 bank_account 的 ACTIVE 账户互斥属跨表不变量，DB 唯一索引仅管单表，须服务层在提交申请与审核通过时复查

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| application_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| application_no | char(19) | UK/NN | APP+yyyyMMdd+8位（13.2/DI-23） |
| user_id | bigint | FK/NN | user.user_id |
| currency_code | char(3) | FK/NN | currency.currency_code |
| status | varchar(20) | NN | PENDING/APPROVED/REJECTED/CANCELLED（13.1 业务申请） |
| pending_marker | tinyint |  | D1/M3：STORED 生成列 IF(status=PENDING,1,NULL)，DB 自动同步 |
| reject_reason | varchar(255) |  |  |
| applied_at | datetime(3) | NN |  |
| reviewed_by | bigint | FK | user.user_id |
| reviewed_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `account_status_log`** — 账户状态变更留痕（7.1 account_status_log）；由触发器 trg_account_status_log 写入（D8）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| log_id | bigint | PK |  |
| account_id | bigint | FK/NN | bank_account.account_id |
| old_status | varchar(20) | NN |  |
| new_status | varchar(20) | NN |  |
| reason | varchar(255) |  |  |
| approval_id | bigint | FK | 关联审核（解挂/解冻/销户） → approval_record.approval_id |
| operator_id | bigint | FK | 触发器写入时可为空=系统 → user.user_id |
| created_at | datetime(3) | NN |  |

**表 `user_limit`** — 用户交易限额（7.1 user_limit）；行于开户或首次调整时创建 默认取 limit_config；调整留痕 limit_change_log

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| limit_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| txn_type | varchar(20) | NN | TRANSFER/PAYMENT/FX/CRYPTO_BUY（表4-8四类） |
| per_txn_limit | decimal(18 |  |  |
| daily_limit | decimal(18 |  |  |
| used_amount | decimal(18 |  |  |
| used_date | date | NN | 日累计惰性重置参照（BR-GEN-02 00:00口径） |
| updated_at | datetime(3) | NN |  |

**表 `limit_config`** — 各交易类型默认值与系统上限（7.1 limit_config）；管理员维护写审计（FR-LIM-03）；seed 按表4-8

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| txn_type | varchar(20) | PK | TRANSFER/PAYMENT/FX/CRYPTO_BUY |
| per_txn_default | decimal(18 |  |  |
| per_txn_max | decimal(18 |  |  |
| daily_default | decimal(18 |  |  |
| daily_max | decimal(18 |  |  |
| is_enabled | tinyint(1) | NN | FR-LIM-03 启用状态 |
| updated_at | datetime(3) | NN |  |

**表 `limit_change_log`** — 限额调整留痕（7.1 limit_change_log，FR-LIM-02/03）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| log_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| txn_type | varchar(20) | NN |  |
| old_per_txn | decimal(18 |  |  |
| old_daily | decimal(18 |  |  |
| new_per_txn | decimal(18 |  |  |
| new_daily | decimal(18 |  |  |
| changed_by | bigint | FK/NN | 本人或管理员 → user.user_id |
| change_reason | varchar(255) |  |  |
| created_at | datetime(3) | NN |  |

### 资金交易域


**表 `transaction`** — 所有资金交易主记录（7.1 transaction/DS-03）；同事务完成余额+流水+订单状态（BR-GEN-03）；锁序=先转出后转入（BR-GEN-12）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| txn_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| txn_no | char(21) | UK/NN | DI-15 TXN+yyyyMMdd+10位 事务内生成（BR-GEN-10） |
| user_id | bigint | FK/NN | user.user_id |
| txn_type | varchar(20) | NN | D7矩阵：TRANSFER/PAYMENT/DEPOSIT_IN/DEPOSIT_OUT/WM_BUY/WM_REDEEM/FUND_SUB/FUND_REDEEM/FX_EXCHANGE/CRYPTO_BUY/CRYPTO_SELL/CARD_PAY/CARD_REPAY/DEMO_DEPOSIT/INTEREST/REVERSAL |
| amount | decimal(18 |  |  |
| currency_code | char(3) | FK/NN | currency.currency_code |
| card_id | bigint | FK | CARD_PAY/CARD_REPAY 类型必填（SP账单归集/还款定位 设计阶段补全） → credit_card.card_id |
| merchant_id | bigint | FK | PAYMENT 类型必填（消费商户 账单明细快照来源） → merchant.merchant_id |
| status | varchar(20) | NN | PENDING/SUCCESS/FAILED/REVERSED（13.1）；成功不可改 只可冲正（BR-TXN-04） |
| biz_order_no | varchar(21) |  | 关联业务单号（DEP/WM/FD/FX/CR/BILL）；权威链接=各订单表txn_id |
| counterparty_snapshot | varchar(64) |  | BR-TXN-06 回单对手方快照（脱敏展示） |
| remark | varchar(128) |  |  |
| txn_time | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |

**表 `account_flow`** — 账户借贷流水（7.1 account_flow）；只追加不改不删（BR-GEN-05）；转账/兑换2条 单边1条 信用卡消费不产生（D7）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| flow_id | bigint | PK |  |
| account_id | bigint | FK/NN | bank_account.account_id |
| txn_id | bigint | FK/NN | transaction.txn_id |
| direction | varchar(10) | NN | DEBIT出/CREDIT入 |
| amount | decimal(18 |  |  |
| currency_code | char(3) | FK/NN | 账户币种冗余（流水自包含 DS-04） → currency.currency_code |
| balance_after | decimal(18 |  |  |
| flow_time | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |

**表 `payee`** — 常用收款人（7.1 payee）；重复账号提示=服务层校验（U-15）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| payee_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| user_id | bigint | FK/NN | user.user_id |
| payee_name | varchar(32) | NN |  |
| payee_account_no | char(16) | NN |  |
| remark | varchar(64) |  |  |
| is_deleted | tinyint(1) | NN | 逻辑删除（BR-GEN-05） |
| created_at | datetime(3) | NN |  |

**表 `merchant`** — 模拟商户（7.1 merchant）；消费仅经系统内商户（2.5）；手续费0（BR-TXN-07）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| merchant_id | bigint | PK |  |
| merchant_name | varchar(64) | NN |  |
| category | varchar(32) | NN | 餐饮/零售/交通等（表7-12 seed 10个） |
| status | varchar(20) | NN | ACTIVE/DISABLED 基础数据可停用（BR-GEN-05） |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `reversal`** — 冲正记录（7.1 reversal）；原交易标记REVERSED 两条均可查（P2功能 表预留）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| reversal_id | bigint | PK |  |
| original_txn_id | bigint | FK/UK/NN | 同一交易只能冲正一次（BR-TXN-05） → transaction.txn_id |
| reversal_txn_id | bigint | FK/UK/NN | 反向交易 → transaction.txn_id |
| reason | varchar(255) | NN |  |
| operator_id | bigint | FK/NN | user.user_id |
| created_at | datetime(3) | NN |  |

**表 `idempotency_key`** — 幂等请求记录（7.1 idempotency_key/D9存储）；24h过期物理清理=「不物理删除」的明示例外（D10，sp_cleanup_idempotency）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| idem_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| api_path | varchar(128) | NN |  |
| idem_key | char(36) | NN | DI-16 UUID |
| request_digest | char(64) | NN | 请求SHA-256摘要 |
| response_body | text |  | 首次执行结果；同键同内容返回原结果 不同内容409（BR-GEN-04） |
| expires_at | datetime(3) | NN | 保留24小时（表7-11） |
| created_at | datetime(3) | NN |  |

### 存款域


**表 `deposit_product`** — 定期存款产品（7.1 deposit_product）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| product_id | bigint | PK |  |
| product_name | varchar(64) | NN |  |
| term_months | smallint | NN | 3/6/12/24/36（BR-DEP-01）seed各1 |
| annual_rate | decimal(9 |  |  |
| min_amount | decimal(18 |  |  |
| currency_code | char(3) | NN | 仅人民币（BR-DEP-01/2.5） |
| status | varchar(20) | NN | ACTIVE/DISABLED 停用不可新购 |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `deposit_contract`** — 用户定期存款（7.1 deposit_contract）；利息=本金*利率*实际天数/365 单利 算头不算尾（BR-DEP-02）；到期顺延按 workday_calendar（BR-DEP-05）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| contract_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| contract_no | char(19) | UK/NN | DEP+yyyyMMdd+8位（13.2） |
| user_id | bigint | FK/NN | user.user_id |
| account_id | bigint | FK/NN | 扣款/支取入账账户 → bank_account.account_id |
| product_id | bigint | FK/NN | deposit_product.product_id |
| principal | decimal(18 |  |  |
| annual_rate_snapshot | decimal(9 |  |  |
| term_months_snapshot | smallint | NN |  |
| start_date | date | NN | 起息日 |
| maturity_date | date | NN | CHECK>=start_date（7.4） |
| early_rate_snapshot | decimal(9 |  |  |
| status | varchar(20) | NN | ACTIVE/MATURED/EARLY_WITHDRAWN/CLOSED（13.1） |
| settled_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `interest_record`** — 定/活期利息记录（7.1 interest_record）；活期0.20%按日计息 季末月20日结息21日入账 仅CNY（BR-DEP-04）；同合同只支付一次（BR-DEP-05）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| record_id | bigint | PK |  |
| biz_key | varchar(64) | UK/NN | 幂等键：DM:{contract}/DE:{contract}/DQ:{account}:{yyyyQ} |
| account_id | bigint | FK/NN | bank_account.account_id |
| contract_id | bigint | FK | 活期利息为空 → deposit_contract.contract_id |
| interest_type | varchar(20) | NN | DEPOSIT_MATURITY/DEPOSIT_EARLY/DEMAND_QUARTERLY |
| period_start | date | NN |  |
| period_end | date | NN |  |
| rate | decimal(9 |  |  |
| days | smallint | NN | 算头不算尾（BR-DEP-02） |
| interest_amount | decimal(18 |  |  |
| status | varchar(20) | NN | PENDING/POSTED/FAILED |
| txn_id | bigint | FK | 入账交易（INTEREST类型） → transaction.txn_id |
| posted_at | datetime(3) |  | 入账时间 |
| created_at | datetime(3) | NN |  |

### 理财域


**表 `wealth_product`** — 理财产品（7.1 wealth_product）；R3需用户主动确认风险提示（BR-WM-01）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| product_id | bigint | PK |  |
| product_name | varchar(64) | NN |  |
| risk_level | varchar(4) | NN | R1/R2/R3（表7-12 seed 4个） |
| term_days | smallint | NN | 30/90/180/365 |
| annual_yield | decimal(9 |  |  |
| min_amount | decimal(18 |  |  |
| early_redeem_enabled | tinyint(1) | NN | BR-WM-04 默认关闭（P2） |
| status | varchar(20) | NN | ON_SALE/OFF_SALE 上下架 |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `wealth_order`** — 理财购买/赎回记录（7.1 wealth_order）；到期批量本息入账 同订单只支付一次（BR-WM-03 sp/批量幂等）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| order_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| order_no | char(18) | UK/NN | WM+yyyyMMdd+8位（13.2） |
| user_id | bigint | FK/NN | user.user_id |
| product_id | bigint | FK/NN | wealth_product.product_id |
| account_id | bigint | FK/NN | 扣款与到期入账账户 → bank_account.account_id |
| amount | decimal(18 |  |  |
| annual_yield_snapshot | decimal(9 |  |  |
| term_days_snapshot | smallint | NN |  |
| start_date | date | NN | 起息日=购买日（BR-WM-02） |
| maturity_date | date | NN |  |
| actual_income | decimal(18 |  |  |
| status | varchar(20) | NN | PENDING/CONFIRMED/MATURED/REDEEMED/REDEEMED_EARLY/CANCELLED（13.1） |
| txn_id | bigint | FK/UK | 购买扣款交易 1:1 → transaction.txn_id |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `wealth_position`** — 理财当前持仓（7.1 wealth_position）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| position_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| product_id | bigint | FK/NN | wealth_product.product_id |
| order_id | bigint | FK/UK/NN | 一单一持仓（7.1 关键属性补全） → wealth_order.order_id |
| principal | decimal(18 |  |  |
| start_date | date | NN |  |
| maturity_date | date | NN |  |
| status | varchar(20) | NN | HOLDING/SETTLED |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `wealth_income`** — 理财收益计提与支付（7.1 wealth_income）；收益与本金分列（BR-STAT-01）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| income_id | bigint | PK |  |
| order_id | bigint | FK/NN | wealth_order.order_id |
| accrual_date | date | NN | 计提日期 |
| amount | decimal(18 |  |  |
| status | varchar(20) | NN | ACCRUED/PAID |
| txn_id | bigint | FK | 支付入账交易 → transaction.txn_id |
| paid_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |

### 基金域


**表 `fund`** — 基金基本信息（7.1 fund）；seed 5只（表7-12）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| fund_id | bigint | PK |  |
| fund_code | varchar(16) | UK/NN |  |
| fund_name | varchar(64) | NN |  |
| fund_type | varchar(32) | NN | 股票型/债券型/货币型等 |
| risk_level | varchar(4) | NN |  |
| status | varchar(20) | NN | ACTIVE/DISABLED |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `fund_nav`** — 每日净值（7.1 fund_nav）；重复发布拒绝或走更正流程（BR-FUND-03）；seed 近90交易日450条

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| nav_id | bigint | PK |  |
| fund_id | bigint | FK/NN | fund.fund_id |
| nav_date | date | NN | 不得晚于业务日期（BR-FUND-03） |
| unit_nav | decimal(18 |  |  |
| published_by | bigint | FK/NN | 管理员按日发布（A-12） → user.user_id |
| published_at | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |

**表 `fund_order`** — 申购/赎回（7.1 fund_order/DS-07）；起购1000 追加1元 单笔上限100万（BR-FUND-01）；最小赎回0.0001份（BR-FUND-02）；T+0模拟即时确认（BR-FUND-05）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| order_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| order_no | char(18) | UK/NN | FD+yyyyMMdd+8位（13.2） |
| user_id | bigint | FK/NN | user.user_id |
| fund_id | bigint | FK/NN | fund.fund_id |
| account_id | bigint | FK/NN | 扣款/入账账户 → bank_account.account_id |
| direction | varchar(10) | NN | SUBSCRIBE/REDEEM |
| amount | decimal(18 |  |  |
| units | decimal(18 |  |  |
| nav_snapshot | decimal(18 |  |  |
| rounding_diff | decimal(18 |  |  |
| realized_income | decimal(18 |  |  |
| status | varchar(20) | NN | PENDING/CONFIRMED/REDEEMED/CANCELLED（13.1） |
| txn_id | bigint | FK/UK | 资金交易 1:1 → transaction.txn_id |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `fund_position`** — 基金当前份额（7.1 fund_position）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| position_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| fund_id | bigint | FK/NN | fund.fund_id |
| units | decimal(18 |  |  |
| avg_cost | decimal(18 |  |  |
| status | varchar(20) | NN | HOLDING/CLOSED |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

### 信用卡域


**表 `card_product`** — 信用卡卡产品配置（7.1 card_product/DS-09，A-24 维护）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| product_id | bigint | PK |  |
| product_name | varchar(64) | NN | 普卡/金卡（表7-12 seed 2） |
| card_level | varchar(16) | NN |  |
| credit_limit_min | decimal(18 |  |  |
| credit_limit_max | decimal(18 |  |  |
| annual_fee_rule | varchar(128) | NN |  |
| status | varchar(20) | NN |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `credit_card_application`** — 信用卡申请与审批过程（7.1 credit_card_application）；同用户最多一张正常或待审核（BR-CARD-01）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| application_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| application_no | char(19) | UK/NN | APP+yyyyMMdd+8位（13.2 业务申请号） |
| user_id | bigint | FK/NN | user.user_id |
| card_product_id | bigint | FK/NN | card_product.product_id |
| occupation | varchar(32) | NN | 7.1 申请资料 |
| annual_income | decimal(18 |  |  |
| approved_limit | decimal(18 |  |  |
| status | varchar(20) | NN | PENDING/APPROVED/REJECTED/CANCELLED（13.1）；通过后才建卡（7.2 1:1） |
| pending_marker | tinyint |  | D1/M3：STORED 生成列 IF(status=PENDING,1,NULL)，DB 自动同步 |
| reject_reason | varchar(255) |  |  |
| applied_at | datetime(3) | NN |  |
| reviewed_by | bigint | FK | user.user_id |
| reviewed_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `credit_card`** — 信用卡账户（7.1 credit_card）；额度调整仅管理员+审计 不追溯已发生交易（BR-CARD-05）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| card_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| card_no | char(19) | UK/NN | Luhn；脱敏展示 |
| user_id | bigint | FK/NN | user.user_id |
| application_id | bigint | FK/UK/NN | 1:1（7.2） → credit_card_application.application_id |
| card_product_id | bigint | FK/NN | card_product.product_id |
| total_limit | decimal(18 |  |  |
| used_limit | decimal(18 |  |  |
| bill_day | tinyint | NN | 每月5日（BR-CARD-01） |
| due_day | tinyint | NN | 每月25日 不顺延（BR-CARD-03） |
| active_marker | tinyint |  | D1/M3：STORED 生成列 IF(status=ACTIVE,1,NULL)，DB 自动同步 |
| status | varchar(20) | NN | ACTIVE/FROZEN/CLOSED（13.1）；冻结禁消费允许还款（BR-TXN-02） |
| issued_at | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `credit_card_bill`** — 月度账单（7.1 credit_card_bill/DS-06）；sp_generate_credit_card_bill 每月5日生成 按卡+账期幂等（D8）；账单周期不重叠（7.4）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| bill_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| bill_no | char(16) | UK/NN | BILL+yyyyMM+6位（13.2） |
| card_id | bigint | FK/NN | credit_card.card_id |
| bill_period | char(6) | NN | DI-21 yyyyMM |
| period_start | date | NN | 上月6日（BR-CARD-03） |
| period_end | date | NN | 本月5日 |
| bill_amount | decimal(18 |  |  |
| paid_amount | decimal(18 |  |  |
| unpaid_amount | decimal(18 |  |  |
| due_date | date | NN | 账单日后第20天=25日 不顺延（BR-CARD-03） |
| overdue_interest | decimal(18 |  |  |
| status | varchar(20) | NN | UNPAID/PARTIALLY_PAID/PAID/OVERDUE（13.1） |
| generated_at | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `bill_item`** — 账单消费明细（7.1 bill_item）；出账后消费进下期（批量按 txn_time 窗口+未入账筛选）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| item_id | bigint | PK |  |
| bill_id | bigint | FK/NN | credit_card_bill.bill_id |
| txn_id | bigint | FK/UK/NN | 一笔消费只入一期账单 → transaction.txn_id |
| merchant_id | bigint | FK | merchant.merchant_id |
| merchant_name_snapshot | varchar(64) | NN | BR-TXN-06 商户名快照 |
| amount | decimal(18 |  |  |
| posted_at | datetime(3) | NN | 入账时间 |
| created_at | datetime(3) | NN |  |

**表 `repayment`** — 信用卡还款记录（7.1 repayment）；支持部分/全额 还款恢复可用额度（BR-CARD-04）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| repayment_id | bigint | PK |  |
| card_id | bigint | FK/NN | credit_card.card_id |
| bill_id | bigint | FK/NN | credit_card_bill.bill_id |
| account_id | bigint | FK/NN | 借记账户扣款 → bank_account.account_id |
| amount | decimal(18 |  |  |
| txn_id | bigint | FK/UK/NN | 资金交易主记录 1:1 → transaction.txn_id |
| status | varchar(20) | NN | SUCCESS/FAILED |
| repaid_at | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |

### 外汇域


**表 `market_data_source`** — 外部行情来源登记（7.1 market_data_source）；适配器隔离 不入资金事务（10.7/BR-GEN-12）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| source_id | bigint | PK |  |
| source_name | varchar(64) | NN | 中国银行外汇牌价/CoinGecko/OKX |
| source_type | varchar(20) | NN | FX/CRYPTO |
| url | varchar(255) | NN |  |
| status | varchar(20) | NN |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `fx_rate_batch`** — 牌价批次（7.1 fx_rate_batch/DS-05来源）；行情有效期60分钟 过期暂停新报价（BR-FX-06）；采集每5分钟+指数退避（预研）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| batch_id | bigint | PK |  |
| source_id | bigint | FK | 关联来源登记；手动批次可空 → market_data_source.source_id |
| source_type | varchar(16) | NN | auto_boc/manual 同表降级（预研） |
| published_at | datetime(3) | NN | 中行发布时间；手动批次为生效时间 |
| collected_at | datetime(3) | NN | 入库时间 监控采集延迟 |
| quote_unit | smallint | NN | 每quote_unit单位外币兑CNY（预研 源口径=100） |
| status | varchar(20) | NN | draft/active/superseded；同一时刻仅一个active 新批激活旧批自动superseded |
| need_confirm | tinyint(1) | NN | 波动>5%需管理员确认（BR-FX-07 表7-11阈值） |
| confirmed_by | bigint | FK | user.user_id |
| confirmed_at | datetime(3) |  |  |
| operator_id | bigint | FK | 手动批次发布人（BR-FX-06 标注来源/发布人/生效时间） → user.user_id |
| source_url | varchar(255) |  | 自动批次存证 |
| remark | varchar(255) |  |  |
| created_at | datetime(3) | NN |  |

**表 `fx_rate_item`** — 币种牌价明细（7.1 fx_rate_item）；视图 v_latest_fx_batch/v_usd_reference_rate 封装读取口径（D5/预研）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| item_id | bigint | PK |  |
| batch_id | bigint | FK/NN | fx_rate_batch.batch_id |
| currency_code | char(3) | FK/NN | ISO码由 currency 维表映射（官网无代码 预研） → currency.currency_code |
| currency_cn_name | varchar(32) | NN | 源快照 如「美元」 |
| spot_buy | decimal(18 |  |  |
| cash_buy | decimal(18 |  |  |
| spot_sell | decimal(18 |  |  |
| cash_sell | decimal(18 |  |  |
| boc_conversion | decimal(18 |  |  |
| norm_spot_buy | decimal(18 |  |  |
| norm_spot_sell | decimal(18 |  |  |
| norm_conversion | decimal(18 |  |  |
| created_at | datetime(3) | NN |  |

**表 `fx_quote`** — 60秒有效报价（7.1 fx_quote/DS-05/DF-14）；一次报价最多成交一次（7.2 1:0..1）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| quote_id | bigint | PK |  |
| public_id | char(36) | UK/NN | quoteId 对外UUID（D4）60秒倒计时载体 |
| user_id | bigint | FK/NN | user.user_id |
| direction | varchar(10) | NN | BUY_FOREX购汇用卖出价/SELL_FOREX结汇用买入价（BR-FX-01） |
| from_currency | char(3) | NN |  |
| to_currency | char(3) | NN |  |
| from_amount | decimal(18 |  |  |
| to_amount_estimated | decimal(18 |  |  |
| rate | decimal(18 |  |  |
| rate_type | varchar(20) | NN | SPOT_SELL/SPOT_BUY |
| batch_id | bigint | FK/NN | 所引牌价批次快照（预研：与批次状态解耦） → fx_rate_batch.batch_id |
| expires_at | datetime(3) | NN | 60秒 可调30-120（表7-11/BR-FX-03） |
| status | varchar(20) | NN | ACTIVE/USED/EXPIRED（13.1）；后端成交时再次校验过期（BR-FX-03） |
| created_at | datetime(3) | NN |  |

**表 `fx_order`** — 外汇成交订单（7.1 fx_order）；手续费0（BR-FX-10）；快照=汇率+来源+来源时间+单位+舍入差额（BR-FX-04）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| order_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| order_no | char(18) | UK/NN | FX+yyyyMMdd+8位（13.2） |
| user_id | bigint | FK/NN | user.user_id |
| quote_id | bigint | FK/UK/NN | 1:0..1（7.2）；成交后报价置USED → fx_quote.quote_id |
| batch_id | bigint | FK/NN | 成交批次 → fx_rate_batch.batch_id |
| from_account_id | bigint | FK/NN | BR-FX-09 同一用户/状态正常/币种匹配 → bank_account.account_id |
| to_account_id | bigint | FK/NN | bank_account.account_id |
| from_currency | char(3) | NN |  |
| to_currency | char(3) | NN |  |
| from_amount | decimal(18 |  |  |
| to_amount | decimal(18 |  |  |
| rate_snapshot | decimal(18 |  |  |
| rounding_diff | decimal(18 |  |  |
| cny_equivalent | decimal(18 |  |  |
| txn_id | bigint | FK/UK/NN | 资金交易 1:1；两侧账户各一条流水（D7） → transaction.txn_id |
| status | varchar(20) | NN | SUCCESS/FAILED（13.1） |
| created_at | datetime(3) | NN |  |

### 加密货币域


**表 `crypto_asset`** — 加密资产（7.1 crypto_asset）；真实行情/模拟交易/公开地址（4.13 边界）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| asset_id | bigint | PK |  |
| asset_code | varchar(16) | UK/NN | BTC/ETH（BR-CR-01 seed 2） |
| asset_name | varchar(64) | NN |  |
| display_decimals | tinyint | NN | 有效精度8位（DI-13 预研 display_decimals） |
| is_active | tinyint(1) | NN |  |
| sort_order | int | NN |  |
| created_at | datetime(3) | NN |  |

**表 `crypto_price`** — 价格快照（7.1 crypto_price）；行情有效期30分钟 过期暂停新交易（BR-CR-01 表7-11）；不得把中行牌价当加密价格（10.7）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| price_id | bigint | PK |  |
| asset_id | bigint | FK/NN | crypto_asset.asset_id |
| source | varchar(16) | NN | coingecko/okx/binance/manual（预研 三级降级） |
| symbol | varchar(32) | NN | 源符号快照 bitcoin/BTC-USDT等 |
| quote_currency | varchar(8) | NN | USD/USDT/CNY 显式区分（预研 OKX计价USDT） |
| price | decimal(24 |  |  |
| bid_price | decimal(24 |  |  |
| ask_price | decimal(24 |  |  |
| usd_cny_rate | decimal(18 |  |  |
| fx_batch_id | bigint | FK | 中行折算价批次 审计追溯（预研§3/D5） → fx_rate_batch.batch_id |
| cny_reference_price | decimal(24 |  |  |
| market_ts | datetime(3) |  | 交易所时间戳；手动发布为NULL |
| collected_at | datetime(3) | NN |  |
| created_at | datetime(3) | NN |  |

**表 `crypto_position`** — 模拟持仓（7.1 crypto_position）；卖出不得超持仓（BR-CR-03）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| position_id | bigint | PK |  |
| user_id | bigint | FK/NN | user.user_id |
| asset_id | bigint | FK/NN | crypto_asset.asset_id |
| quantity | decimal(36 |  |  |
| avg_cost | decimal(24 |  |  |
| realized_income | decimal(18 |  |  |
| status | varchar(20) | NN | HOLDING/CLOSED |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `crypto_order`** — 模拟买卖订单（7.1 crypto_order）；不涉及私钥/链上转账（BR-CR-05）；限额按CNY计入（表4-8 加密买入）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| order_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| order_no | char(18) | UK/NN | CR+yyyyMMdd+8位（13.2） |
| user_id | bigint | FK/NN | user.user_id |
| asset_id | bigint | FK/NN | crypto_asset.asset_id |
| account_id | bigint | FK/NN | CNY结算账户 → bank_account.account_id |
| direction | varchar(4) | NN | BUY/SELL |
| quantity | decimal(36 |  |  |
| price_snapshot | decimal(24 |  |  |
| price_id | bigint | FK/NN | 来源价格记录 审计（预研：快照crypto_price_id） → crypto_price.price_id |
| usd_price | decimal(24 |  |  |
| usd_cny_rate | decimal(18 |  |  |
| cny_amount | decimal(18 |  |  |
| realized_income | decimal(18 |  |  |
| txn_id | bigint | FK/UK/NN | 资金交易 1:1；扣款+订单+持仓同事务（BR-CR-02） → transaction.txn_id |
| status | varchar(20) | NN | SUCCESS/FAILED（13.1） |
| created_at | datetime(3) | NN |  |

**表 `demo_wallet_address`** — 演示钱包地址展示（7.1 demo_wallet_address）；二维码前端生成 内容仅地址（10.7）；链上余额不并入模拟持仓（4.13.1）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| address_id | bigint | PK |  |
| asset_id | bigint | FK/NN | crypto_asset.asset_id |
| network | varchar(32) | NN | Bitcoin/Ethereum |
| address | varchar(128) | NN | 仅公开地址；Ethereum用EIP-55校验和（BR-CR-05）；不存私钥/助记词 |
| label | varchar(64) |  |  |
| explorer_url_template | varchar(255) |  | 前端拼外链 新窗口+离开提示（10.7） |
| status | varchar(20) | NN |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

### 管理与任务域


**表 `approval_record`** — 各类业务审核（7.1 approval_record）；申请:审核=1:1（7.2）；审核通过触发业务对象创建/状态变更（13.1）；审核期间账户保持LOST/FROZEN原状态

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| approval_id | bigint | PK |  |
| public_id | char(36) | UK/NN |  |
| approval_no | char(19) | UK/NN | APV+yyyyMMdd+8位（13.2；需求原文yyyMMdd为笔误 D4已记录） |
| biz_type | varchar(32) | NN | ACCOUNT_OPEN/UNLOSS/UNFREEZE/CLOSE_ACCOUNT/CREDIT_CARD/REAL_NAME_CHANGE |
| biz_id | bigint | NN | 业务对象ID（申请表或账户） |
| apply_detail | varchar(512) |  | 挂失/解挂/销户/实名变更等申请数据摘要 JSON（无独立申请表的流程承载于此） |
| applicant_id | bigint | FK/NN | user.user_id |
| approver_id | bigint | FK | user.user_id |
| result | varchar(20) | NN | PENDING/APPROVED/REJECTED（13.1）；重复审核拒绝 |
| reason | varchar(255) |  | 拒绝理由/审核意见 保留（13.1） |
| applied_at | datetime(3) | NN |  |
| reviewed_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |
| updated_at | datetime(3) | NN |  |

**表 `batch_job`** — 批量任务（7.1 batch_job/DS-08）；按业务日期幂等 不可重复触发（13.1）；1万账户5分钟（NFR-PERF-06）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| job_id | bigint | PK |  |
| job_no | varchar(24) | UK/NN | JOB+yyyyMMdd+类型+4位（13.2） |
| job_type | varchar(32) | NN | DEPOSIT_MATURITY/DEMAND_INTEREST/CREDIT_BILL/WEALTH_MATURITY/IDEM_CLEANUP/LIMIT_RESET/FX_COLLECT/CRYPTO_COLLECT |
| biz_date | date | NN | 业务日期（BR-GEN-02） |
| status | varchar(20) | NN | RUNNING/SUCCESS/FAILED/PARTIAL（13.1）；PARTIAL只重试失败对象 |
| total_count | int | NN |  |
| success_count | int | NN |  |
| fail_count | int | NN |  |
| retry_count | smallint | NN | 最多3次（表7-11） |
| started_at | datetime(3) | NN |  |
| finished_at | datetime(3) |  |  |
| created_at | datetime(3) | NN |  |

**表 `batch_job_log`** — 任务执行明细（7.1 batch_job_log）；保留≥1年 失败留至问题关闭（7.7）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| log_id | bigint | PK |  |
| job_id | bigint | FK/NN | batch_job.job_id |
| object_type | varchar(32) | NN | CONTRACT/ORDER/ACCOUNT/CARD等 |
| object_id | varchar(64) | NN |  |
| result | varchar(20) | NN | SUCCESS/FAILED/SKIPPED |
| error_message | varchar(512) |  |  |
| created_at | datetime(3) | NN |  |

**表 `workday_calendar`** — 工作日历（7.1 workday_calendar）；到期顺延（BR-DEP-05）与批量业务日期；信用卡还款日不顺延（BR-CARD-03）不使用本表

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| cal_date | date | PK |  |
| is_workday | tinyint(1) | NN |  |
| holiday_name | varchar(64) |  |  |
| cal_year | smallint | NN |  |

**表 `system_config`** — 系统参数（7.1 system_config/D9存储）；不硬编码 管理员范围内调整+审计（FR-ADM-08）

| 字段 | 类型 | 键 | 说明 |
|---|---|---|---|
| config_key | varchar(64) | PK | 表7-11 共13项 |
| config_value | varchar(255) | NN |  |
| value_type | varchar(16) | NN | INT/DECIMAL/BOOL/DURATION/STRING |
| value_range | varchar(64) |  | 可调范围（表7-11）如 10-60 |
| description | varchar(255) |  |  |
| updated_by | bigint | FK | user.user_id |
| updated_at | datetime(3) | NN |  |
