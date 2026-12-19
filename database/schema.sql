-- =====================================================================
-- IndBank 网上银行系统 · 数据库创建脚本（DDL）
-- 库名 indbank · MariaDB 11.8 (InnoDB, utf8mb4/utf8mb4_unicode_ci)
--
-- 事实源：docs/design/schema.dbml（59 实体，需求 V1.2 §7.1 + CP11 扩展 4 表）
-- 生成方式：dbml2sql(@dbml/cli) 导出初稿 → database/tools/refine_schema.py 精修
--   （外键/索引自 DBML 重新解析生成；注入 CHECK/表选项/时间戳默认值；
--     追加视图/触发器/存储过程段）。修改表结构请先改 DBML 再重新生成。
--
-- 执行（root，LF 换行必须——.gitattributes 已强制 *.sql eol=lf）：
--   bash scripts/wsl/db-reset.sh          # 全量重建
--   sudo mariadb < database/schema.sql    # 单独执行
-- 应用账号 bank_app 仅有 SELECT/INSERT/UPDATE/DELETE/EXECUTE/SHOW VIEW。
-- =====================================================================

CREATE DATABASE IF NOT EXISTS `indbank` CHARACTER SET utf8mb4 COLLATE utf8mb4_unicode_ci;
USE `indbank`;
SET NAMES utf8mb4;

CREATE TABLE `user` (

  `user_id` bigint PRIMARY KEY AUTO_INCREMENT COMMENT 'DI-01 不对外暴露',
  `public_id` char(36) UNIQUE NOT NULL COMMENT 'UUID 对外标识（D4）',
  `username` varchar(32) UNIQUE NOT NULL COMMENT 'DI-02 4-20位字母数字下划线',
  `real_name` varchar(32) NOT NULL COMMENT '实名；页面脱敏展示',
  `id_card_cipher` varbinary(512) NOT NULL COMMENT 'DI-04 密文 AES-GCM 密钥环境变量（D2）',
  `id_card_bidx` char(64) UNIQUE NOT NULL COMMENT 'HMAC-SHA256 盲索引 支撑唯一约束（D2）',
  `phone` char(11) UNIQUE NOT NULL COMMENT 'DI-03 登录标识故置于 user（7.1 关键属性非穷尽）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/DISABLED/LOCKED（13.1）',
  `must_change_password` tinyint(1) NOT NULL DEFAULT 0 COMMENT '管理员首登强制改密（表7-12）',
  `last_login_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_user_1` CHECK (status IN ('ACTIVE','DISABLED','LOCKED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='普通用户与管理员账号（7.1 user）；密码哈希不存本表，规范化后统一落 security_credential（第5章转换说明）';

CREATE TABLE `role` (

  `role_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `role_code` varchar(32) UNIQUE NOT NULL COMMENT 'USER/ADMIN（3.1 RBAC）',
  `role_name` varchar(64) NOT NULL,
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_role_1` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='RBAC 角色定义（7.1 role）；角色在服务端判定（3.1）';

CREATE TABLE `user_role` (

  `id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `role_id` bigint NOT NULL,
  `assigned_at` datetime(3) NOT NULL,
  UNIQUE KEY `uk_user_role_user_id_role_id` (`user_id`, `role_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='用户-角色分配（7.1 user_role）；管理员默认不办理个人业务（2.3 角色边界）';

CREATE TABLE `user_profile` (

  `user_id` bigint PRIMARY KEY COMMENT '1:1 于 user',
  `email` varchar(64),
  `address` varchar(128),
  `occupation` varchar(32),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='非关键个人资料（7.1 user_profile）；手机号为登录标识上移至 user；实名信息变更走审核（FR-PROF-03 + approval_record）';

CREATE TABLE `security_credential` (

  `credential_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `credential_type` varchar(20) NOT NULL COMMENT 'LOGIN/TRADE 登录密码/交易密码',
  `credential_hash` varchar(255) NOT NULL COMMENT 'DI-05 Argon2id 或 bcrypt（D12 方案报告给出 实测B3）',
  `fail_count` int NOT NULL DEFAULT 0 COMMENT '连续失败次数',
  `lock_until` datetime(3) COMMENT '登录5次锁15分钟；交易密码5次锁30分钟（表7-11）',
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_security_credential_user_id_credential_type` (`user_id`, `credential_type`),
  CONSTRAINT `chk_security_credential_1` CHECK (credential_type IN ('LOGIN','TRADE')),
  CONSTRAINT `chk_security_credential_2` CHECK (fail_count >= 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='凭据与失败锁定（7.1 security_credential）；不存明文或可逆密文（7.6）';

CREATE TABLE `privacy_consent` (

  `consent_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `policy_version` varchar(16) NOT NULL COMMENT '条款版本（U-44）',
  `consented_at` datetime(3) NOT NULL,
  `ip_address` varchar(45),
  UNIQUE KEY `uk_privacy_consent_user_id_policy_version` (`user_id`, `policy_version`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='隐私条款确认留痕（7.1 privacy_consent，FR-PROF-05）';

CREATE TABLE `user_session` (

  `session_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL COMMENT '会话管理页撤销用（U-05）',
  `user_id` bigint NOT NULL,
  `endpoint` varchar(10) NOT NULL COMMENT 'USER/ADMIN 双端会话隔离（DF-27）',
  `token_hash` char(64) UNIQUE NOT NULL COMMENT '令牌SHA-256；明文不入URL/日志（10.3）',
  `ip_address` varchar(45),
  `user_agent` varchar(255),
  `last_active_at` datetime(3) NOT NULL,
  `expires_at` datetime(3) NOT NULL COMMENT '空闲30分钟/绝对12小时（表7-11）',
  `revoked_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_user_session_user_id_endpoint` (`user_id`, `endpoint`),
  KEY `idx_user_session_expires_at` (`expires_at`),
  CONSTRAINT `chk_user_session_1` CHECK (endpoint IN ('USER','ADMIN'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='登录会话（7.1 user_session）；超时与失效由参数驱动';

CREATE TABLE `login_log` (

  `log_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint COMMENT '用户名不存在时为空',
  `username_attempt` varchar(32) NOT NULL,
  `login_type` varchar(10) NOT NULL COMMENT 'USER/ADMIN（DF-01/DF-26）',
  `ip_address` varchar(45) NOT NULL,
  `device_info` varchar(255),
  `result` varchar(20) NOT NULL COMMENT 'SUCCESS/FAILED',
  `fail_reason` varchar(128),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_login_log_user_id_created_at` (`user_id`, `created_at`),
  KEY `idx_login_log_created_at` (`created_at`),
  CONSTRAINT `chk_login_log_1` CHECK (result IN ('SUCCESS','FAILED')),
  CONSTRAINT `chk_login_log_2` CHECK (login_type IN ('USER','ADMIN'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='登录成功/失败记录（7.1 login_log）；保留≥1年（7.7）';

CREATE TABLE `login_challenge` (

  `challenge_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `user_id` bigint NOT NULL,
  `endpoint` varchar(10) NOT NULL COMMENT 'USER/ADMIN',
  `reason` varchar(20) NOT NULL COMMENT 'NEW_IP/NEW_UA/NEW_IP_AND_UA',
  `ip_address` varchar(45) NOT NULL,
  `device_info` varchar(255) NOT NULL DEFAULT '',
  `ua_fingerprint` varchar(64) NOT NULL,
  `code_hash` char(64) NOT NULL COMMENT 'SHA-256(6位模拟手机验证码)',
  `fail_count` int NOT NULL DEFAULT 0,
  `expires_at` datetime(3) NOT NULL,
  `used_at` datetime(3) NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_login_challenge_user_created` (`user_id`, `created_at`),
  KEY `idx_login_challenge_expires` (`expires_at`),
  CONSTRAINT `chk_login_challenge_1` CHECK (endpoint IN ('USER','ADMIN')),
  CONSTRAINT `chk_login_challenge_2` CHECK (reason IN ('NEW_IP','NEW_UA','NEW_IP_AND_UA')),
  CONSTRAINT `fk_login_challenge_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='异常登录环境模拟手机验证码挑战（CP13）';

CREATE TABLE `audit_log` (

  `log_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `operator_id` bigint COMMENT '系统批量任务时为空',
  `operator_role` varchar(32),
  `action_type` varchar(32) NOT NULL COMMENT '登录/资金/审核/基础数据/批量/冲正等（BR-GEN-07）',
  `object_type` varchar(32) NOT NULL,
  `object_id` varchar(64),
  `before_value` text COMMENT '修改前后值（FR-ADM-07）',
  `after_value` text,
  `request_id` char(36) COMMENT '10.2 requestId 日志追踪',
  `ip_address` varchar(45),
  `result` varchar(20) NOT NULL COMMENT 'SUCCESS/FAILED',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_audit_log_operator_id_created_at` (`operator_id`, `created_at`),
  KEY `idx_audit_log_object_type_object_id` (`object_type`, `object_id`),
  KEY `idx_audit_log_created_at` (`created_at`),
  CONSTRAINT `chk_audit_log_1` CHECK (result IN ('SUCCESS','FAILED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='关键操作审计（7.1 audit_log，D7 存储）；只写不改；不含密码/令牌/完整敏感信息（7.6）';

CREATE TABLE `currency` (

  `currency_code` char(3) PRIMARY KEY COMMENT 'DI-08 ISO4217；seed CNY/USD/EUR/JPY/GBP/HKD',
  `currency_name_cn` varchar(32) NOT NULL,
  `currency_name_en` varchar(32) COMMENT '英文名我方维护（预研：源不提供）',
  `decimal_places` tinyint NOT NULL COMMENT 'JPY=0 其余=2（DI-09）',
  `is_active` tinyint(1) NOT NULL DEFAULT 1 COMMENT '开放兑换子集控制（预研）',
  `sort_order` int NOT NULL DEFAULT 0,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_currency_1` CHECK (decimal_places BETWEEN 0 AND 4)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='币种与精度维表（7.1 currency）；表可容纳45币种 系统开放6种';

CREATE TABLE `bank_account` (

  `account_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `account_no` char(16) UNIQUE NOT NULL COMMENT 'DI-06 前4位机构码+12位序列',
  `user_id` bigint NOT NULL,
  `currency_code` char(3) NOT NULL,
  `balance` decimal(18,2) NOT NULL DEFAULT 0 COMMENT 'CHECK>=0；D6冗余：与流水同事务+核对视图',
  `frozen_amount` decimal(18,2) NOT NULL DEFAULT 0 COMMENT 'DI-22 CHECK>=0且<=balance；可用=余额-冻结（BR-GEN-09）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/FROZEN/LOST/CLOSED（13.1）；迁移受BR-ACC-02状态机',
  `active_marker` tinyint AS (IF(`status` = 'ACTIVE', 1, NULL)) STORED COMMENT 'D1/M3：STORED 生成列，由 status 自动派生，DB 级同步唯一性',
  `account_alias` varchar(32) COMMENT 'BR-ACC-06 仅本人可见',
  `default_marker` tinyint COMMENT 'D1同款NULL技巧：默认账户=1 其余NULL（BR-ACC-06）',
  `opened_at` datetime(3) NOT NULL,
  `closed_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_user_ccy_active` (`user_id`, `currency_code`, `active_marker`),
  UNIQUE KEY `uk_user_default` (`user_id`, `default_marker`),
  KEY `idx_bank_account_user_id` (`user_id`),
  CONSTRAINT `chk_bank_account_1` CHECK (balance >= 0),
  CONSTRAINT `chk_bank_account_2` CHECK (frozen_amount >= 0),
  CONSTRAINT `chk_bank_account_3` CHECK (frozen_amount <= balance),
  CONSTRAINT `chk_bank_account_4` CHECK (status IN ('ACTIVE','FROZEN','LOST','CLOSED')),
  CONSTRAINT `chk_bank_account_5` CHECK (default_marker IS NULL OR default_marker = 1)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='活期账户（7.1 bank_account）；审核通过后创建 初始ACTIVE（BR-ACC-01）；销户保留历史（7.7）';

CREATE TABLE `bank_card` (

  `card_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `card_no` char(19) UNIQUE NOT NULL COMMENT 'DI-07 Luhn校验；展示脱敏',
  `account_id` bigint UNIQUE NOT NULL COMMENT '1:1 于账户（7.2）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/LOST/FROZEN/CLOSED（13.1）；挂失即时生效与账户联动（BR-ACC-03）',
  `issued_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_bank_card_1` CHECK (status IN ('ACTIVE','LOST','FROZEN','CLOSED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='借记卡（7.1 bank_card）；开户审核通过随账户创建';

CREATE TABLE `account_application` (

  `application_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `application_no` char(19) UNIQUE NOT NULL COMMENT 'APP+yyyyMMdd+8位（13.2/DI-23）',
  `user_id` bigint NOT NULL,
  `currency_code` char(3) NOT NULL,
  `status` varchar(20) NOT NULL DEFAULT 'PENDING' COMMENT 'PENDING/APPROVED/REJECTED/CANCELLED（13.1 业务申请）',
  `pending_marker` tinyint AS (IF(`status` = 'PENDING', 1, NULL)) STORED COMMENT 'D1/M3：STORED 生成列，由 status 自动派生，DB 级同步唯一性',
  `reject_reason` varchar(255),
  `applied_at` datetime(3) NOT NULL,
  `reviewed_by` bigint,
  `reviewed_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_user_ccy_pending` (`user_id`, `currency_code`, `pending_marker`),
  KEY `idx_account_application_status_applied_at` (`status`, `applied_at`),
  CONSTRAINT `chk_account_application_1` CHECK (status IN ('PENDING','APPROVED','REJECTED','CANCELLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='开户审核流程（7.1 account_application）；同用户同币种最多一个待审核（BR-ACC-01）；通过后建户建卡；M2：与 bank_account 的 ACTIVE 账户互斥属跨表不变量，DB 唯一索引仅管单表，须服务层在提交申请与审核通过时复查';

CREATE TABLE `account_status_log` (

  `log_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `account_id` bigint NOT NULL,
  `old_status` varchar(20) NOT NULL,
  `new_status` varchar(20) NOT NULL,
  `reason` varchar(255),
  `approval_id` bigint COMMENT '关联审核（解挂/解冻/销户）',
  `operator_id` bigint COMMENT '触发器写入时可为空=系统',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_account_status_log_account_id_created_at` (`account_id`, `created_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='账户状态变更留痕（7.1 account_status_log）；由触发器 trg_account_status_log 写入（D8）';

CREATE TABLE `user_limit` (

  `limit_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `txn_type` varchar(20) NOT NULL COMMENT 'TRANSFER/PAYMENT/FX/CRYPTO_BUY（表4-8四类）',
  `per_txn_limit` decimal(18,2) NOT NULL COMMENT '不得超过 limit_config 上限（FR-LIM-02）',
  `daily_limit` decimal(18,2) NOT NULL,
  `used_amount` decimal(18,2) NOT NULL DEFAULT 0 COMMENT 'D6冗余/D9原子更新；只计SUCCESS；FX/CRYPTO按CNY等值（BR-FX-08）',
  `used_date` date NOT NULL COMMENT '日累计惰性重置参照（BR-GEN-02 00:00口径）',
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_user_limit_user_id_txn_type` (`user_id`, `txn_type`),
  CONSTRAINT `chk_user_limit_1` CHECK (per_txn_limit > 0),
  CONSTRAINT `chk_user_limit_2` CHECK (daily_limit > 0),
  CONSTRAINT `chk_user_limit_3` CHECK (daily_limit >= per_txn_limit),
  CONSTRAINT `chk_user_limit_4` CHECK (used_amount >= 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='用户交易限额（7.1 user_limit）；行于开户或首次调整时创建 默认取 limit_config；调整留痕 limit_change_log';

CREATE TABLE `limit_config` (

  `txn_type` varchar(20) PRIMARY KEY COMMENT 'TRANSFER/PAYMENT/FX/CRYPTO_BUY',
  `per_txn_default` decimal(18,2) NOT NULL COMMENT '表4-8：转账5万/消费2万/外汇5万等值/加密2万',
  `per_txn_max` decimal(18,2) NOT NULL COMMENT '表4-8：50万/10万/20万等值/10万',
  `daily_default` decimal(18,2) NOT NULL COMMENT '表4-8：20万/5万/20万等值/5万',
  `daily_max` decimal(18,2) NOT NULL COMMENT '表4-8：100万/20万/50万等值/20万',
  `is_enabled` tinyint(1) NOT NULL DEFAULT 1 COMMENT 'FR-LIM-03 启用状态',
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_limit_config_1` CHECK (per_txn_default > 0),
  CONSTRAINT `chk_limit_config_2` CHECK (per_txn_max >= per_txn_default),
  CONSTRAINT `chk_limit_config_3` CHECK (daily_default >= per_txn_default),
  CONSTRAINT `chk_limit_config_4` CHECK (daily_max >= daily_default)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='各交易类型默认值与系统上限（7.1 limit_config）；管理员维护写审计（FR-LIM-03）；seed 按表4-8';

CREATE TABLE `limit_change_log` (

  `log_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `txn_type` varchar(20) NOT NULL,
  `old_per_txn` decimal(18,2) NOT NULL,
  `old_daily` decimal(18,2) NOT NULL,
  `new_per_txn` decimal(18,2) NOT NULL,
  `new_daily` decimal(18,2) NOT NULL,
  `changed_by` bigint NOT NULL COMMENT '本人或管理员',
  `change_reason` varchar(255),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_limit_change_log_user_id_created_at` (`user_id`, `created_at`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='限额调整留痕（7.1 limit_change_log，FR-LIM-02/03）';

CREATE TABLE `transaction` (

  `txn_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `txn_no` char(21) UNIQUE NOT NULL COMMENT 'DI-15 TXN+yyyyMMdd+10位 事务内生成（BR-GEN-10）',
  `user_id` bigint NOT NULL,
  `txn_type` varchar(20) NOT NULL COMMENT 'D7矩阵：TRANSFER/PAYMENT/DEPOSIT_IN/DEPOSIT_OUT/WM_BUY/WM_REDEEM/FUND_SUB/FUND_REDEEM/FX_EXCHANGE/CRYPTO_BUY/CRYPTO_SELL/CARD_PAY/CARD_REPAY/DEMO_DEPOSIT/INTEREST/REVERSAL',
  `amount` decimal(18,2) NOT NULL COMMENT 'CHECK>0（7.4）；JPY整数位由服务层保证（D11）',
  `currency_code` char(3) NOT NULL,
  `card_id` bigint COMMENT 'CARD_PAY/CARD_REPAY 类型必填（SP账单归集/还款定位 设计阶段补全）',
  `merchant_id` bigint COMMENT 'PAYMENT 类型必填（消费商户 账单明细快照来源）',
  `status` varchar(20) NOT NULL COMMENT 'PENDING/SUCCESS/FAILED/REVERSED（13.1）；成功不可改 只可冲正（BR-TXN-04）',
  `biz_order_no` varchar(21) COMMENT '关联业务单号（DEP/WM/FD/FX/CR/BILL）；权威链接=各订单表txn_id',
  `counterparty_snapshot` varchar(64) COMMENT 'BR-TXN-06 回单对手方快照（脱敏展示）',
  `remark` varchar(128),
  `txn_time` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_transaction_user_id_txn_time` (`user_id`, `txn_time`),
  KEY `idx_transaction_txn_type_txn_time` (`txn_type`, `txn_time`),
  KEY `idx_transaction_status` (`status`),
  CONSTRAINT `chk_transaction_1` CHECK (amount > 0),
  CONSTRAINT `chk_transaction_2` CHECK (status IN ('PENDING','SUCCESS','FAILED','REVERSED')),
  CONSTRAINT `chk_transaction_3` CHECK ((txn_type NOT IN ('CARD_PAY','CARD_REPAY') OR card_id IS NOT NULL)),
  CONSTRAINT `chk_transaction_4` CHECK ((txn_type NOT IN ('PAYMENT','CARD_PAY') OR merchant_id IS NOT NULL))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='所有资金交易主记录（7.1 transaction/DS-03）；同事务完成余额+流水+订单状态（BR-GEN-03）；锁序=先转出后转入（BR-GEN-12）';

CREATE TABLE `account_flow` (

  `flow_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `account_id` bigint NOT NULL,
  `txn_id` bigint NOT NULL,
  `direction` varchar(10) NOT NULL COMMENT 'DEBIT出/CREDIT入',
  `amount` decimal(18,2) NOT NULL COMMENT 'CHECK>0',
  `currency_code` char(3) NOT NULL COMMENT '账户币种冗余（流水自包含 DS-04）',
  `balance_after` decimal(18,2) NOT NULL COMMENT 'DI-19 交易后余额',
  `flow_time` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_account_flow_account_id_flow_time` (`account_id`, `flow_time`),
  KEY `idx_account_flow_txn_id` (`txn_id`),
  CONSTRAINT `chk_account_flow_1` CHECK (amount > 0),
  CONSTRAINT `chk_account_flow_2` CHECK (direction IN ('DEBIT','CREDIT'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='账户借贷流水（7.1 account_flow）；只追加不改不删（BR-GEN-05）；转账/兑换2条 单边1条 信用卡消费不产生（D7）';

CREATE TABLE `payee` (

  `payee_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `user_id` bigint NOT NULL,
  `payee_name` varchar(32) NOT NULL,
  `payee_account_no` char(16) NOT NULL,
  `remark` varchar(64),
  `is_deleted` tinyint(1) NOT NULL DEFAULT 0 COMMENT '逻辑删除（BR-GEN-05）',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_payee_user_id_is_deleted` (`user_id`, `is_deleted`)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='常用收款人（7.1 payee）；重复账号提示=服务层校验（U-15）';

CREATE TABLE `merchant` (

  `merchant_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL COMMENT 'D4 对外标识（CP1 补齐：原设计遗漏，迁移 cp1-5.sql 同步）',
  `merchant_name` varchar(64) NOT NULL,
  `category` varchar(32) NOT NULL COMMENT '餐饮/零售/交通等（表7-12 seed 10个）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/DISABLED 基础数据可停用（BR-GEN-05）',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_merchant_1` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='模拟商户（7.1 merchant）；消费仅经系统内商户（2.5）；手续费0（BR-TXN-07）';

CREATE TABLE `reversal` (

  `reversal_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `original_txn_id` bigint UNIQUE NOT NULL COMMENT '同一交易只能冲正一次（BR-TXN-05）',
  `reversal_txn_id` bigint UNIQUE NOT NULL COMMENT '反向交易',
  `reason` varchar(255) NOT NULL,
  `operator_id` bigint NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='冲正记录（7.1 reversal）；原交易标记REVERSED 两条均可查（P2功能 表预留）';

CREATE TABLE `idempotency_key` (

  `idem_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `api_path` varchar(128) NOT NULL,
  `idem_key` char(36) NOT NULL COMMENT 'DI-16 UUID',
  `request_digest` char(64) NOT NULL COMMENT '请求SHA-256摘要',
  `response_body` text COMMENT '首次执行结果；同键同内容返回原结果 不同内容409（BR-GEN-04）',
  `expires_at` datetime(3) NOT NULL COMMENT '保留24小时（表7-11）',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_user_api_key` (`user_id`, `api_path`, `idem_key`),
  KEY `idx_idempotency_key_expires_at` (`expires_at`),
  CONSTRAINT `chk_idempotency_key_1` CHECK (expires_at > created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='幂等请求记录（7.1 idempotency_key/D9存储）；24h过期物理清理=「不物理删除」的明示例外（D10，sp_cleanup_idempotency）';

CREATE TABLE `deposit_product` (

  `product_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL COMMENT 'D4 对外标识（CP 补齐，迁移 cp1-5.sql 同步）',
  `product_name` varchar(64) NOT NULL,
  `term_months` smallint NOT NULL COMMENT '3/6/12/24/36（BR-DEP-01）seed各1',
  `annual_rate` decimal(9,6) NOT NULL COMMENT 'DI-14；调息只影响新合同（BR-DEP-06）',
  `min_amount` decimal(18,2) NOT NULL DEFAULT 1000 COMMENT '起存默认1000元（BR-DEP-01）',
  `currency_code` char(3) NOT NULL DEFAULT 'CNY' COMMENT '仅人民币（BR-DEP-01/2.5）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/DISABLED 停用不可新购',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_deposit_product_1` CHECK (term_months IN (3,6,12,24,36)),
  CONSTRAINT `chk_deposit_product_2` CHECK (annual_rate > 0),
  CONSTRAINT `chk_deposit_product_3` CHECK (min_amount > 0),
  CONSTRAINT `chk_deposit_product_4` CHECK (currency_code = 'CNY'),
  CONSTRAINT `chk_deposit_product_5` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='定期存款产品（7.1 deposit_product）';

CREATE TABLE `deposit_contract` (

  `contract_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `contract_no` char(19) UNIQUE NOT NULL COMMENT 'DEP+yyyyMMdd+8位（13.2）',
  `user_id` bigint NOT NULL,
  `account_id` bigint NOT NULL COMMENT '扣款/支取入账账户',
  `product_id` bigint NOT NULL,
  `principal` decimal(18,2) NOT NULL COMMENT 'CHECK>0',
  `annual_rate_snapshot` decimal(9,6) NOT NULL COMMENT '合同利率不随产品调息变化（BR-DEP-06）',
  `term_months_snapshot` smallint NOT NULL,
  `start_date` date NOT NULL COMMENT '起息日',
  `maturity_date` date NOT NULL COMMENT 'CHECK>=start_date（7.4）',
  `early_rate_snapshot` decimal(9,6) COMMENT '提前支取按活期0.20%（BR-DEP-03）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/MATURED/EARLY_WITHDRAWN/CLOSED（13.1）',
  `settled_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  KEY `idx_deposit_contract_user_id` (`user_id`),
  KEY `idx_status_maturity` (`status`, `maturity_date`),
  CONSTRAINT `chk_deposit_contract_1` CHECK (principal > 0),
  CONSTRAINT `chk_deposit_contract_2` CHECK (maturity_date >= start_date),
  CONSTRAINT `chk_deposit_contract_3` CHECK (annual_rate_snapshot > 0),
  CONSTRAINT `chk_deposit_contract_4` CHECK (status IN ('ACTIVE','MATURED','EARLY_WITHDRAWN','CLOSED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='用户定期存款（7.1 deposit_contract）；利息=本金*利率*实际天数/365 单利 算头不算尾（BR-DEP-02）；到期顺延按 workday_calendar（BR-DEP-05）';

CREATE TABLE `interest_record` (

  `record_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `biz_key` varchar(64) UNIQUE NOT NULL COMMENT '幂等键：DM:{contract}/DE:{contract}/DQ:{account}:{yyyyQ}',
  `account_id` bigint NOT NULL,
  `contract_id` bigint COMMENT '活期利息为空',
  `interest_type` varchar(20) NOT NULL COMMENT 'DEPOSIT_MATURITY/DEPOSIT_EARLY/DEMAND_QUARTERLY',
  `period_start` date NOT NULL,
  `period_end` date NOT NULL,
  `rate` decimal(9,6) NOT NULL,
  `days` smallint NOT NULL COMMENT '算头不算尾（BR-DEP-02）',
  `interest_amount` decimal(18,2) NOT NULL COMMENT 'CHECK>0',
  `status` varchar(20) NOT NULL COMMENT 'PENDING/POSTED/FAILED',
  `txn_id` bigint COMMENT '入账交易（INTEREST类型）',
  `posted_at` datetime(3) COMMENT '入账时间',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_interest_record_account_id_created_at` (`account_id`, `created_at`),
  CONSTRAINT `chk_interest_record_1` CHECK (interest_amount > 0),
  CONSTRAINT `chk_interest_record_2` CHECK (days >= 0),
  CONSTRAINT `chk_interest_record_3` CHECK (period_end >= period_start),
  CONSTRAINT `chk_interest_record_4` CHECK (interest_type IN ('DEPOSIT_MATURITY','DEPOSIT_EARLY','DEMAND_QUARTERLY')),
  CONSTRAINT `chk_interest_record_5` CHECK (status IN ('PENDING','POSTED','FAILED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='定/活期利息记录（7.1 interest_record）；活期0.20%按日计息 季末月20日结息21日入账 仅CNY（BR-DEP-04）；同合同只支付一次（BR-DEP-05）';

CREATE TABLE `wealth_product` (

  `product_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL COMMENT 'D4 对外标识（CP 补齐，迁移 cp1-5.sql 同步）',
  `product_name` varchar(64) NOT NULL,
  `risk_level` varchar(4) NOT NULL COMMENT 'R1/R2/R3（表7-12 seed 4个）',
  `term_days` smallint NOT NULL COMMENT '30/90/180/365',
  `annual_yield` decimal(9,6) NOT NULL COMMENT '预期年化',
  `min_amount` decimal(18,2) NOT NULL COMMENT '起购金额（BR-WM-01）',
  `early_redeem_enabled` tinyint(1) NOT NULL DEFAULT 0 COMMENT 'BR-WM-04 默认关闭（P2）',
  `status` varchar(20) NOT NULL DEFAULT 'ON_SALE' COMMENT 'ON_SALE/OFF_SALE 上下架',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_wealth_product_1` CHECK (term_days > 0),
  CONSTRAINT `chk_wealth_product_2` CHECK (annual_yield > 0),
  CONSTRAINT `chk_wealth_product_3` CHECK (min_amount > 0),
  CONSTRAINT `chk_wealth_product_4` CHECK (risk_level IN ('R1','R2','R3')),
  CONSTRAINT `chk_wealth_product_5` CHECK (status IN ('ON_SALE','OFF_SALE'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='理财产品（7.1 wealth_product）；R3需用户主动确认风险提示（BR-WM-01）';

CREATE TABLE `wealth_order` (

  `order_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `order_no` char(18) UNIQUE NOT NULL COMMENT 'WM+yyyyMMdd+8位（13.2）',
  `user_id` bigint NOT NULL,
  `product_id` bigint NOT NULL,
  `account_id` bigint NOT NULL COMMENT '扣款与到期入账账户',
  `amount` decimal(18,2) NOT NULL COMMENT '本金 CHECK>0',
  `annual_yield_snapshot` decimal(9,6) NOT NULL COMMENT 'BR-WM-05 产品降息不影响已购',
  `term_days_snapshot` smallint NOT NULL,
  `start_date` date NOT NULL COMMENT '起息日=购买日（BR-WM-02）',
  `maturity_date` date NOT NULL,
  `actual_income` decimal(18,2) COMMENT '=本金*年化*实际天数/365 算头不算尾（BR-WM-02）',
  `status` varchar(20) NOT NULL COMMENT 'PENDING/CONFIRMED/MATURED/REDEEMED/REDEEMED_EARLY/CANCELLED（13.1）',
  `txn_id` bigint UNIQUE COMMENT '购买扣款交易 1:1',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  KEY `idx_wealth_order_user_id` (`user_id`),
  KEY `idx_wealth_order_status_maturity_date` (`status`, `maturity_date`),
  CONSTRAINT `chk_wealth_order_1` CHECK (amount > 0),
  CONSTRAINT `chk_wealth_order_2` CHECK (maturity_date >= start_date),
  CONSTRAINT `chk_wealth_order_3` CHECK (status IN ('PENDING','CONFIRMED','MATURED','REDEEMED','REDEEMED_EARLY','CANCELLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='理财购买/赎回记录（7.1 wealth_order）；到期批量本息入账 同订单只支付一次（BR-WM-03 sp/批量幂等）';

CREATE TABLE `wealth_position` (

  `position_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `product_id` bigint NOT NULL,
  `order_id` bigint UNIQUE NOT NULL COMMENT '一单一持仓（7.1 关键属性补全）',
  `principal` decimal(18,2) NOT NULL,
  `start_date` date NOT NULL,
  `maturity_date` date NOT NULL,
  `status` varchar(20) NOT NULL COMMENT 'HOLDING/SETTLED',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  KEY `idx_wealth_position_user_id_status` (`user_id`, `status`),
  CONSTRAINT `chk_wealth_position_1` CHECK (principal > 0),
  CONSTRAINT `chk_wealth_position_2` CHECK (status IN ('HOLDING','SETTLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='理财当前持仓（7.1 wealth_position）';

CREATE TABLE `wealth_income` (

  `income_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `order_id` bigint NOT NULL,
  `accrual_date` date NOT NULL COMMENT '计提日期',
  `amount` decimal(18,2) NOT NULL COMMENT 'CHECK>0',
  `status` varchar(20) NOT NULL COMMENT 'ACCRUED/PAID',
  `txn_id` bigint COMMENT '支付入账交易',
  `paid_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_wealth_income_order_id_accrual_date` (`order_id`, `accrual_date`),
  CONSTRAINT `chk_wealth_income_1` CHECK (amount > 0),
  CONSTRAINT `chk_wealth_income_2` CHECK (status IN ('ACCRUED','PAID'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='理财收益计提与支付（7.1 wealth_income）；收益与本金分列（BR-STAT-01）';

CREATE TABLE `fund` (

  `fund_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `fund_code` varchar(16) UNIQUE NOT NULL,
  `fund_name` varchar(64) NOT NULL,
  `fund_type` varchar(32) NOT NULL COMMENT '股票型/债券型/货币型等',
  `risk_level` varchar(4) NOT NULL,
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/DISABLED',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_fund_1` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='基金基本信息（7.1 fund）；seed 5只（表7-12）';

CREATE TABLE `fund_nav` (

  `nav_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `fund_id` bigint NOT NULL,
  `nav_date` date NOT NULL COMMENT '不得晚于业务日期（BR-FUND-03）',
  `unit_nav` decimal(18,6) NOT NULL COMMENT 'DI-11 CHECK>0',
  `published_by` bigint NOT NULL COMMENT '管理员按日发布（A-12）',
  `published_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_fund_nav_fund_id_nav_date` (`fund_id`, `nav_date`),
  CONSTRAINT `chk_fund_nav_1` CHECK (unit_nav > 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='每日净值（7.1 fund_nav）；重复发布拒绝或走更正流程（BR-FUND-03）；seed 近90交易日450条';

CREATE TABLE `fund_order` (

  `order_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `order_no` char(18) UNIQUE NOT NULL COMMENT 'FD+yyyyMMdd+8位（13.2）',
  `user_id` bigint NOT NULL,
  `fund_id` bigint NOT NULL,
  `account_id` bigint NOT NULL COMMENT '扣款/入账账户',
  `direction` varchar(10) NOT NULL COMMENT 'SUBSCRIBE/REDEEM',
  `amount` decimal(18,2) COMMENT '申购=扣款金额 赎回=到账金额',
  `units` decimal(18,4) COMMENT 'DI-12 份额=金额/净值 4位',
  `nav_snapshot` decimal(18,6) NOT NULL COMMENT '成交净值快照 历史不随最新净值变化（BR-FUND-03）',
  `rounding_diff` decimal(18,2) COMMENT 'BR-FUND-01 舍入差额计入基金损益调整并记录',
  `realized_income` decimal(18,2) COMMENT '赎回时确认（BR-FUND-04）',
  `status` varchar(20) NOT NULL COMMENT 'PENDING/CONFIRMED/REDEEMED/CANCELLED（13.1）',
  `txn_id` bigint UNIQUE COMMENT '资金交易 1:1',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  KEY `idx_fund_order_user_id_created_at` (`user_id`, `created_at`),
  KEY `idx_fund_order_fund_id` (`fund_id`),
  CONSTRAINT `chk_fund_order_1` CHECK (direction IN ('SUBSCRIBE','REDEEM')),
  CONSTRAINT `chk_fund_order_2` CHECK (nav_snapshot > 0),
  CONSTRAINT `chk_fund_order_3` CHECK (units >= 0),
  CONSTRAINT `chk_fund_order_4` CHECK (status IN ('PENDING','CONFIRMED','REDEEMED','CANCELLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='申购/赎回（7.1 fund_order/DS-07）；起购1000 追加1元 单笔上限100万（BR-FUND-01）；最小赎回0.0001份（BR-FUND-02）；T+0模拟即时确认（BR-FUND-05）';

CREATE TABLE `fund_position` (

  `position_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `fund_id` bigint NOT NULL,
  `units` decimal(18,4) NOT NULL DEFAULT 0 COMMENT 'D6冗余；<0.0001视为清仓（DI-12）',
  `avg_cost` decimal(18,6) NOT NULL DEFAULT 0 COMMENT '移动加权平均成本；浮动收益=(最新净值-均本)*份额（BR-FUND-04）',
  `status` varchar(20) NOT NULL COMMENT 'HOLDING/CLOSED',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_fund_position_user_id_fund_id` (`user_id`, `fund_id`),
  CONSTRAINT `chk_fund_position_1` CHECK (units >= 0),
  CONSTRAINT `chk_fund_position_2` CHECK (avg_cost >= 0),
  CONSTRAINT `chk_fund_position_3` CHECK (status IN ('HOLDING','CLOSED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='基金当前份额（7.1 fund_position）';

CREATE TABLE `card_product` (

  `product_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL COMMENT 'D4 对外标识（CP 补齐，迁移 cp1-5.sql 同步）',
  `product_name` varchar(64) NOT NULL COMMENT '普卡/金卡（表7-12 seed 2）',
  `card_level` varchar(16) NOT NULL,
  `credit_limit_min` decimal(18,2) NOT NULL COMMENT '5000（BR-CARD-01）',
  `credit_limit_max` decimal(18,2) NOT NULL COMMENT '50000（BR-CARD-01）',
  `annual_fee_rule` varchar(128) NOT NULL,
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_card_product_1` CHECK (credit_limit_min > 0),
  CONSTRAINT `chk_card_product_2` CHECK (credit_limit_max >= credit_limit_min),
  CONSTRAINT `chk_card_product_3` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='信用卡卡产品配置（7.1 card_product/DS-09，A-24 维护）';

CREATE TABLE `credit_card_application` (

  `application_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `application_no` char(19) UNIQUE NOT NULL COMMENT 'APP+yyyyMMdd+8位（13.2 业务申请号）',
  `user_id` bigint NOT NULL,
  `card_product_id` bigint NOT NULL,
  `occupation` varchar(32) NOT NULL COMMENT '7.1 申请资料',
  `annual_income` decimal(18,2) NOT NULL,
  `approved_limit` decimal(18,2) COMMENT '审批额度5000-50000（BR-CARD-01）',
  `status` varchar(20) NOT NULL DEFAULT 'PENDING' COMMENT 'PENDING/APPROVED/REJECTED/CANCELLED（13.1）；通过后才建卡（7.2 1:1）',
  `pending_marker` tinyint AS (IF(`status` = 'PENDING', 1, NULL)) STORED COMMENT 'D1/M3：STORED 生成列，由 status 自动派生，DB 级同步唯一性',
  `reject_reason` varchar(255),
  `applied_at` datetime(3) NOT NULL,
  `reviewed_by` bigint,
  `reviewed_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_user_pending` (`user_id`, `pending_marker`),
  KEY `idx_credit_card_application_status_applied_at` (`status`, `applied_at`),
  CONSTRAINT `chk_credit_card_application_1` CHECK (status IN ('PENDING','APPROVED','REJECTED','CANCELLED')),
  CONSTRAINT `chk_credit_card_application_2` CHECK (approved_limit IS NULL OR (approved_limit BETWEEN 5000 AND 50000)),
  CONSTRAINT `chk_credit_card_application_3` CHECK (annual_income >= 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='信用卡申请与审批过程（7.1 credit_card_application）；同用户最多一张正常或待审核（BR-CARD-01）';

CREATE TABLE `credit_card` (

  `card_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `card_no` char(19) UNIQUE NOT NULL COMMENT 'Luhn；脱敏展示',
  `user_id` bigint NOT NULL,
  `application_id` bigint UNIQUE NOT NULL COMMENT '1:1（7.2）',
  `card_product_id` bigint NOT NULL,
  `total_limit` decimal(18,2) NOT NULL COMMENT 'CHECK 5000-50000',
  `used_limit` decimal(18,2) NOT NULL DEFAULT 0 COMMENT 'D6冗余；可用=总额度-已用-未还利息费用（BR-CARD-05）',
  `bill_day` tinyint NOT NULL DEFAULT 5 COMMENT '每月5日（BR-CARD-01）',
  `due_day` tinyint NOT NULL DEFAULT 25 COMMENT '每月25日 不顺延（BR-CARD-03）',
  `active_marker` tinyint AS (IF(`status` = 'ACTIVE', 1, NULL)) STORED COMMENT 'D1/M3：STORED 生成列，由 status 自动派生，DB 级同步唯一性',
  `status` varchar(20) NOT NULL COMMENT 'ACTIVE/FROZEN/CLOSED（13.1）；冻结禁消费允许还款（BR-TXN-02）',
  `issued_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_user_active` (`user_id`, `active_marker`),
  CONSTRAINT `chk_credit_card_1` CHECK (total_limit BETWEEN 5000 AND 50000),
  CONSTRAINT `chk_credit_card_2` CHECK (used_limit >= 0),
  CONSTRAINT `chk_credit_card_3` CHECK (status IN ('ACTIVE','FROZEN','CLOSED')),
  CONSTRAINT `chk_credit_card_4` CHECK (bill_day BETWEEN 1 AND 28),
  CONSTRAINT `chk_credit_card_5` CHECK (due_day BETWEEN 1 AND 28)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='信用卡账户（7.1 credit_card）；额度调整仅管理员+审计 不追溯已发生交易（BR-CARD-05）';

CREATE TABLE `credit_card_bill` (

  `bill_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `bill_no` char(16) UNIQUE NOT NULL COMMENT 'BILL+yyyyMM+6位（13.2）',
  `card_id` bigint NOT NULL,
  `bill_period` char(6) NOT NULL COMMENT 'DI-21 yyyyMM',
  `period_start` date NOT NULL COMMENT '上月6日（BR-CARD-03）',
  `period_end` date NOT NULL COMMENT '本月5日',
  `bill_amount` decimal(18,2) NOT NULL,
  `paid_amount` decimal(18,2) NOT NULL DEFAULT 0,
  `unpaid_amount` decimal(18,2) NOT NULL COMMENT 'D6冗余=账单-已还 CHECK>=0',
  `due_date` date NOT NULL COMMENT '账单日后第20天=25日 不顺延（BR-CARD-03）',
  `overdue_interest` decimal(18,2) COMMENT 'P2 日利率0.05%（BR-CARD-06）',
  `status` varchar(20) NOT NULL COMMENT 'UNPAID/PARTIALLY_PAID/PAID/OVERDUE（13.1）',
  `generated_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_credit_card_bill_card_id_bill_period` (`card_id`, `bill_period`),
  KEY `idx_credit_card_bill_status_due_date` (`status`, `due_date`),
  CONSTRAINT `chk_credit_card_bill_1` CHECK (bill_amount >= 0),
  CONSTRAINT `chk_credit_card_bill_2` CHECK (paid_amount >= 0),
  CONSTRAINT `chk_credit_card_bill_3` CHECK (unpaid_amount >= 0),
  CONSTRAINT `chk_credit_card_bill_4` CHECK (period_end >= period_start),
  CONSTRAINT `chk_credit_card_bill_5` CHECK (due_date >= period_end),
  CONSTRAINT `chk_credit_card_bill_6` CHECK (status IN ('UNPAID','PARTIALLY_PAID','PAID','OVERDUE'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='月度账单（7.1 credit_card_bill/DS-06）；sp_generate_credit_card_bill 每月5日生成 按卡+账期幂等（D8）；账单周期不重叠（7.4）';

CREATE TABLE `bill_item` (

  `item_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `bill_id` bigint NOT NULL,
  `txn_id` bigint UNIQUE NOT NULL COMMENT '一笔消费只入一期账单',
  `merchant_id` bigint,
  `merchant_name_snapshot` varchar(64) NOT NULL COMMENT 'BR-TXN-06 商户名快照',
  `amount` decimal(18,2) NOT NULL,
  `posted_at` datetime(3) NOT NULL COMMENT '入账时间',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_bill_item_bill_id_txn_id` (`bill_id`, `txn_id`),
  CONSTRAINT `chk_bill_item_1` CHECK (amount > 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='账单消费明细（7.1 bill_item）；出账后消费进下期（批量按 txn_time 窗口+未入账筛选）';

CREATE TABLE `repayment` (

  `repayment_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `card_id` bigint NOT NULL,
  `bill_id` bigint NOT NULL,
  `account_id` bigint NOT NULL COMMENT '借记账户扣款',
  `amount` decimal(18,2) NOT NULL COMMENT 'CHECK>0 且<=未还金额（BR-CARD-04）',
  `txn_id` bigint UNIQUE NOT NULL COMMENT '资金交易主记录 1:1',
  `status` varchar(20) NOT NULL COMMENT 'SUCCESS/FAILED',
  `repaid_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_repayment_card_id_repaid_at` (`card_id`, `repaid_at`),
  CONSTRAINT `chk_repayment_1` CHECK (amount > 0),
  CONSTRAINT `chk_repayment_2` CHECK (status IN ('SUCCESS','FAILED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='信用卡还款记录（7.1 repayment）；支持部分/全额 还款恢复可用额度（BR-CARD-04）';

CREATE TABLE `market_data_source` (

  `source_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `source_name` varchar(64) NOT NULL COMMENT '中国银行外汇牌价/CoinGecko/OKX',
  `source_type` varchar(20) NOT NULL COMMENT 'FX/CRYPTO',
  `url` varchar(255) NOT NULL,
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_market_data_source_1` CHECK (source_type IN ('FX','CRYPTO')),
  CONSTRAINT `chk_market_data_source_2` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='外部行情来源登记（7.1 market_data_source）；适配器隔离 不入资金事务（10.7/BR-GEN-12）';

CREATE TABLE `fx_rate_batch` (

  `batch_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `source_id` bigint COMMENT '关联来源登记；手动批次可空',
  `source_type` varchar(16) NOT NULL COMMENT 'auto_boc/manual 同表降级（预研）',
  `published_at` datetime(3) NOT NULL COMMENT '中行发布时间；手动批次为生效时间',
  `collected_at` datetime(3) NOT NULL COMMENT '入库时间 监控采集延迟',
  `quote_unit` smallint NOT NULL DEFAULT 100 COMMENT '每quote_unit单位外币兑CNY（预研 源口径=100）',
  `status` varchar(20) NOT NULL DEFAULT 'draft' COMMENT 'draft/active/superseded；同一时刻仅一个active 新批激活旧批自动superseded',
  `need_confirm` tinyint(1) NOT NULL DEFAULT 0 COMMENT '波动>5%需管理员确认（BR-FX-07 表7-11阈值）',
  `confirmed_by` bigint,
  `confirmed_at` datetime(3),
  `operator_id` bigint COMMENT '手动批次发布人（BR-FX-06 标注来源/发布人/生效时间）',
  `source_url` varchar(255) COMMENT '自动批次存证',
  `remark` varchar(255),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_source_published` (`source_type`, `published_at`),
  KEY `idx_fx_rate_batch_status_published_at` (`status`, `published_at`),
  CONSTRAINT `chk_fx_rate_batch_1` CHECK (quote_unit > 0),
  CONSTRAINT `chk_fx_rate_batch_2` CHECK (source_type IN ('auto_boc','manual')),
  CONSTRAINT `chk_fx_rate_batch_3` CHECK (status IN ('draft','active','superseded'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='牌价批次（7.1 fx_rate_batch/DS-05来源）；行情有效期60分钟 过期暂停新报价（BR-FX-06）；采集每5分钟+指数退避（预研）';

CREATE TABLE `fx_rate_item` (

  `item_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `batch_id` bigint NOT NULL,
  `currency_code` char(3) NOT NULL COMMENT 'ISO码由 currency 维表映射（官网无代码 预研）',
  `currency_cn_name` varchar(32) NOT NULL COMMENT '源快照 如「美元」',
  `spot_buy` decimal(18,8) COMMENT '现汇买入 每quote_unit源值；部分币种为空NULLable（预研）；精度按需求18,8（D3）',
  `cash_buy` decimal(18,8) COMMENT '现钞买入',
  `spot_sell` decimal(18,8) COMMENT '现汇卖出',
  `cash_sell` decimal(18,8) COMMENT '现钞卖出',
  `boc_conversion` decimal(18,8) COMMENT '中行折算价；USD行=全系统USD→CNY参考（D5）',
  `norm_spot_buy` decimal(18,8) COMMENT '归一化=源值/quote_unit（DI-10 保存来源单位与归一化价格）',
  `norm_spot_sell` decimal(18,8),
  `norm_conversion` decimal(18,8),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_fx_rate_item_batch_id_currency_code` (`batch_id`, `currency_code`),
  CONSTRAINT `chk_fx_rate_item_1` CHECK (spot_buy IS NULL OR spot_buy > 0),
  CONSTRAINT `chk_fx_rate_item_2` CHECK (spot_sell IS NULL OR spot_sell > 0),
  CONSTRAINT `chk_fx_rate_item_3` CHECK (norm_spot_buy IS NULL OR norm_spot_buy > 0),
  CONSTRAINT `chk_fx_rate_item_4` CHECK (norm_spot_sell IS NULL OR norm_spot_sell > 0),
  CONSTRAINT `chk_fx_rate_item_5` CHECK (norm_conversion IS NULL OR norm_conversion > 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='币种牌价明细（7.1 fx_rate_item）；视图 v_latest_fx_batch/v_usd_reference_rate 封装读取口径（D5/预研）';

CREATE TABLE `fx_quote` (

  `quote_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL COMMENT 'quoteId 对外UUID（D4）60秒倒计时载体',
  `user_id` bigint NOT NULL,
  `direction` varchar(10) NOT NULL COMMENT 'BUY_FOREX购汇用卖出价/SELL_FOREX结汇用买入价（BR-FX-01）',
  `from_currency` char(3) NOT NULL,
  `to_currency` char(3) NOT NULL,
  `from_amount` decimal(18,2) NOT NULL,
  `to_amount_estimated` decimal(18,2) NOT NULL COMMENT '预计到账（DS-05）',
  `rate` decimal(18,8) NOT NULL COMMENT '归一化汇率快照',
  `rate_type` varchar(20) NOT NULL COMMENT 'SPOT_SELL/SPOT_BUY',
  `batch_id` bigint NOT NULL COMMENT '所引牌价批次快照（预研：与批次状态解耦）',
  `expires_at` datetime(3) NOT NULL COMMENT '60秒 可调30-120（表7-11/BR-FX-03）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE' COMMENT 'ACTIVE/USED/EXPIRED（13.1）；后端成交时再次校验过期（BR-FX-03）',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_fx_quote_user_id_created_at` (`user_id`, `created_at`),
  KEY `idx_fx_quote_status_expires_at` (`status`, `expires_at`),
  CONSTRAINT `chk_fx_quote_1` CHECK (from_amount > 0),
  CONSTRAINT `chk_fx_quote_2` CHECK (to_amount_estimated > 0),
  CONSTRAINT `chk_fx_quote_3` CHECK (rate > 0),
  CONSTRAINT `chk_fx_quote_4` CHECK (direction IN ('BUY_FOREX','SELL_FOREX')),
  CONSTRAINT `chk_fx_quote_5` CHECK (rate_type IN ('SPOT_SELL','SPOT_BUY')),
  CONSTRAINT `chk_fx_quote_6` CHECK (status IN ('ACTIVE','USED','EXPIRED')),
  CONSTRAINT `chk_fx_quote_7` CHECK (expires_at > created_at)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='60秒有效报价（7.1 fx_quote/DS-05/DF-14）；一次报价最多成交一次（7.2 1:0..1）';

CREATE TABLE `fx_order` (

  `order_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `order_no` char(18) UNIQUE NOT NULL COMMENT 'FX+yyyyMMdd+8位（13.2）',
  `user_id` bigint NOT NULL,
  `quote_id` bigint UNIQUE NOT NULL COMMENT '1:0..1（7.2）；成交后报价置USED',
  `batch_id` bigint NOT NULL COMMENT '成交批次',
  `from_account_id` bigint NOT NULL COMMENT 'BR-FX-09 同一用户/状态正常/币种匹配',
  `to_account_id` bigint NOT NULL,
  `from_currency` char(3) NOT NULL,
  `to_currency` char(3) NOT NULL,
  `from_amount` decimal(18,2) NOT NULL,
  `to_amount` decimal(18,2) NOT NULL COMMENT '按目标币种精度四舍五入 JPY取0位（BR-FX-05）',
  `rate_snapshot` decimal(18,8) NOT NULL COMMENT '成交汇率 不得用最新汇率重算（BR-FX-04）',
  `rounding_diff` decimal(18,2) NOT NULL DEFAULT 0 COMMENT '舍入差额（BR-FX-05）',
  `cny_equivalent` decimal(18,2) NOT NULL COMMENT '人民币等值 供限额（BR-FX-08 单笔5万/日20万等值）',
  `txn_id` bigint UNIQUE NOT NULL COMMENT '资金交易 1:1；两侧账户各一条流水（D7）',
  `status` varchar(20) NOT NULL COMMENT 'SUCCESS/FAILED（13.1）',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_fx_order_user_id_created_at` (`user_id`, `created_at`),
  CONSTRAINT `chk_fx_order_1` CHECK (from_amount > 0),
  CONSTRAINT `chk_fx_order_2` CHECK (to_amount > 0),
  CONSTRAINT `chk_fx_order_3` CHECK (rate_snapshot > 0),
  CONSTRAINT `chk_fx_order_4` CHECK (rounding_diff >= 0),
  CONSTRAINT `chk_fx_order_5` CHECK (cny_equivalent > 0),
  CONSTRAINT `chk_fx_order_6` CHECK (status IN ('SUCCESS','FAILED')),
  CONSTRAINT `chk_fx_order_7` CHECK (from_account_id <> to_account_id)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='外汇成交订单（7.1 fx_order）；手续费0（BR-FX-10）；快照=汇率+来源+来源时间+单位+舍入差额（BR-FX-04）';

CREATE TABLE `crypto_asset` (

  `asset_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `asset_code` varchar(16) UNIQUE NOT NULL COMMENT 'BTC/ETH（BR-CR-01 seed 2）',
  `asset_name` varchar(64) NOT NULL,
  `display_decimals` tinyint NOT NULL DEFAULT 8 COMMENT '有效精度8位（DI-13 预研 display_decimals）',
  `is_active` tinyint(1) NOT NULL DEFAULT 1,
  `sort_order` int NOT NULL DEFAULT 0,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  CONSTRAINT `chk_crypto_asset_1` CHECK (display_decimals BETWEEN 1 AND 18)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='加密资产（7.1 crypto_asset）；真实行情/模拟交易/公开地址（4.13 边界）';

CREATE TABLE `crypto_price` (

  `price_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `asset_id` bigint NOT NULL,
  `source` varchar(16) NOT NULL COMMENT 'coingecko/okx/binance/manual（预研 三级降级）',
  `symbol` varchar(32) NOT NULL COMMENT '源符号快照 bitcoin/BTC-USDT等',
  `quote_currency` varchar(8) NOT NULL COMMENT 'USD/USDT/CNY 显式区分（预研 OKX计价USDT）',
  `price` decimal(24,8) NOT NULL COMMENT '源币种价格（预研 覆盖8位小数）',
  `bid_price` decimal(24,8) COMMENT 'OKX提供 CoinGecko无 NULLable',
  `ask_price` decimal(24,8),
  `usd_cny_rate` decimal(18,8) COMMENT 'USD/CNY参考汇率快照（BR-CR-06 可追溯换算）',
  `fx_batch_id` bigint COMMENT '中行折算价批次 审计追溯（预研§3/D5）',
  `cny_reference_price` decimal(24,8) COMMENT '人民币参考价（7.1）=price*usd_cny_rate 口径',
  `market_ts` datetime(3) COMMENT '交易所时间戳；手动发布为NULL',
  `collected_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_source_symbol_ts` (`source`, `symbol`, `market_ts`),
  KEY `idx_crypto_price_asset_id_collected_at` (`asset_id`, `collected_at`),
  CONSTRAINT `chk_crypto_price_1` CHECK (price > 0),
  CONSTRAINT `chk_crypto_price_2` CHECK (quote_currency IN ('USD','USDT','CNY'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='价格快照（7.1 crypto_price）；行情有效期30分钟 过期暂停新交易（BR-CR-01 表7-11）；不得把中行牌价当加密价格（10.7）';

CREATE TABLE `crypto_position` (

  `position_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `user_id` bigint NOT NULL,
  `asset_id` bigint NOT NULL,
  `quantity` decimal(36,18) NOT NULL DEFAULT 0 COMMENT 'DI-13 有效8位；D6冗余',
  `avg_cost` decimal(24,8) NOT NULL DEFAULT 0 COMMENT 'CNY平均成本 移动加权（BR-CR-04）',
  `realized_income` decimal(18,2) NOT NULL DEFAULT 0 COMMENT 'D6冗余 累计已实现收益；与浮动收益分列不重复计入（BR-CR-04/BR-STAT-01）',
  `status` varchar(20) NOT NULL COMMENT 'HOLDING/CLOSED',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_crypto_position_user_id_asset_id` (`user_id`, `asset_id`),
  CONSTRAINT `chk_crypto_position_1` CHECK (quantity >= 0),
  CONSTRAINT `chk_crypto_position_2` CHECK (avg_cost >= 0)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='模拟持仓（7.1 crypto_position）；卖出不得超持仓（BR-CR-03）';

CREATE TABLE `crypto_order` (

  `order_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `order_no` char(18) UNIQUE NOT NULL COMMENT 'CR+yyyyMMdd+8位（13.2）',
  `user_id` bigint NOT NULL,
  `asset_id` bigint NOT NULL,
  `network` varchar(32) NOT NULL COMMENT '交易链（CP11；引用 crypto_network.network_code）',
  `account_id` bigint NOT NULL COMMENT 'CNY结算账户',
  `direction` varchar(4) NOT NULL COMMENT 'BUY/SELL',
  `quantity` decimal(36,18) NOT NULL COMMENT 'CHECK>0 有效8位；买入=CNY金额/参考价（BR-CR-02）',
  `price_snapshot` decimal(24,8) NOT NULL COMMENT 'CNY参考价快照',
  `price_id` bigint NOT NULL COMMENT '来源价格记录 审计（预研：快照crypto_price_id）',
  `usd_price` decimal(24,8) COMMENT 'USD源价',
  `usd_cny_rate` decimal(18,8) COMMENT 'BR-CR-06 换算过程可追溯',
  `cny_amount` decimal(18,2) NOT NULL COMMENT '结算金额：买=扣款 卖=入账；卖=数量*参考价 2位（BR-CR-03）',
  `realized_income` decimal(18,2) COMMENT '卖出确认 按平均成本（BR-CR-04）',
  `txn_id` bigint UNIQUE NOT NULL COMMENT '资金交易 1:1；扣款+订单+持仓同事务（BR-CR-02）',
  `status` varchar(20) NOT NULL COMMENT 'SUCCESS/FAILED（13.1）',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  KEY `idx_crypto_order_user_id_created_at` (`user_id`, `created_at`),
  KEY `idx_crypto_order_asset_id` (`asset_id`),
  CONSTRAINT `chk_crypto_order_1` CHECK (quantity > 0),
  CONSTRAINT `chk_crypto_order_2` CHECK (price_snapshot > 0),
  CONSTRAINT `chk_crypto_order_3` CHECK (cny_amount > 0),
  CONSTRAINT `chk_crypto_order_4` CHECK (direction IN ('BUY','SELL')),
  CONSTRAINT `chk_crypto_order_5` CHECK (status IN ('SUCCESS','FAILED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='模拟买卖订单（7.1 crypto_order）；不涉及私钥/链上转账（BR-CR-05）；限额按CNY计入（表4-8 加密买入）';

CREATE TABLE `demo_wallet_address` (

  `address_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `asset_id` bigint NOT NULL,
  `network` varchar(32) NOT NULL COMMENT 'Bitcoin/Ethereum',
  `address` varchar(128) NOT NULL COMMENT '仅公开地址；Ethereum用EIP-55校验和（BR-CR-05）；不存私钥/助记词',
  `label` varchar(64),
  `explorer_url_template` varchar(255) COMMENT '前端拼外链 新窗口+离开提示（10.7）',
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_demo_wallet_address_asset_id_network` (`asset_id`, `network`),
  CONSTRAINT `chk_demo_wallet_address_1` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='演示钱包地址展示（7.1 demo_wallet_address）；二维码前端生成 内容仅地址（10.7）；链上余额不并入模拟持仓（4.13.1）';

CREATE TABLE `crypto_network` (

  `network_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `asset_id` bigint NOT NULL,
  `network_code` varchar(32) NOT NULL COMMENT 'Bitcoin/Ethereum；与 demo_wallet_address.network 同口径',
  `network_name` varchar(64) NOT NULL,
  `address_format` varchar(24) NOT NULL COMMENT 'BTC_BASE58_BECH32/EVM_HEX；地址校验分支键（AddressRules.h）',
  `explorer_url_template` varchar(255) COMMENT '前端拼外链 新窗口+离开提示（10.7）',
  `sort_order` int NOT NULL DEFAULT 0,
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_crypto_network_asset_code` (`asset_id`, `network_code`),
  CONSTRAINT `chk_crypto_network_1` CHECK (status IN ('ACTIVE','DISABLED')),
  CONSTRAINT `chk_crypto_network_2` CHECK (address_format IN ('BTC_BASE58_BECH32','EVM_HEX'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='交易链字典（CP11）；订单/用户钱包按 (asset_id,network_code) 引用；扩展=加资产+字典行+校验分支';

CREATE TABLE `user_wallet_address` (

  `wallet_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `user_id` bigint NOT NULL,
  `asset_id` bigint NOT NULL,
  `network` varchar(32) NOT NULL,
  `address` varchar(128) NOT NULL COMMENT '仅公开地址，无私钥（BR-CR-05）；仅审核通过时变更',
  `label` varchar(64),
  `status` varchar(20) NOT NULL DEFAULT 'ACTIVE',
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_user_wallet` (`user_id`, `asset_id`, `network`),
  CONSTRAINT `chk_user_wallet_address_1` CHECK (status IN ('ACTIVE','DISABLED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='用户自有钱包（CP11）；每用户每资产每链一个地址；添加/修改均走 WALLET_CHANGE 审核';

CREATE TABLE `user_wallet_change` (

  `change_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `application_no` char(18) UNIQUE NOT NULL COMMENT 'WA+yyyyMMdd+8位（复用 seq_app）',
  `user_id` bigint NOT NULL,
  `wallet_id` bigint COMMENT 'ADD 申请时 NULL，审核通过后回填',
  `change_type` varchar(8) NOT NULL COMMENT 'ADD/MODIFY',
  `asset_id` bigint NOT NULL,
  `network` varchar(32) NOT NULL,
  `old_address` varchar(128) COMMENT 'MODIFY 时旧地址快照',
  `new_address` varchar(128) NOT NULL,
  `label` varchar(64),
  `status` varchar(20) NOT NULL DEFAULT 'PENDING',
  `reject_reason` varchar(255),
  `reviewed_by` bigint,
  `reviewed_at` datetime(3),
  `applied_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  `pending_wallet_marker` bigint AS (IF(`status` = 'PENDING' AND `change_type` = 'MODIFY', `wallet_id`, NULL)) STORED COMMENT 'D1/M3：在途修改唯一（每钱包至多一条）',
  `pending_add_marker` varchar(80) AS (IF(`status` = 'PENDING' AND `change_type` = 'ADD', CONCAT(`user_id`, ':', `asset_id`, ':', `network`), NULL)) STORED COMMENT 'D1/M3：在途添加唯一（每人每资产每链至多一条）',
  UNIQUE KEY `uk_pending_wallet` (`pending_wallet_marker`),
  UNIQUE KEY `uk_pending_add` (`pending_add_marker`),
  KEY `idx_uwc_user_applied` (`user_id`, `applied_at`),
  CONSTRAINT `chk_user_wallet_change_1` CHECK (status IN ('PENDING','APPROVED','REJECTED')),
  CONSTRAINT `chk_user_wallet_change_2` CHECK (change_type IN ('ADD','MODIFY'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='钱包添加/修改申请（CP11）；approval_record biz_type=WALLET_CHANGE biz_id=change_id；审核通过触发钱包创建/地址变更';

CREATE TABLE `crypto_kline` (

  `kline_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `asset_id` bigint NOT NULL,
  `interval_minutes` int NOT NULL COMMENT '1/5/60/1440',
  `bucket_ts` datetime(3) NOT NULL COMMENT 'UTC 桶起点（OKX ts 毫秒换算；1Dutc 日桶对齐）',
  `open` decimal(24,8) NOT NULL,
  `high` decimal(24,8) NOT NULL,
  `low` decimal(24,8) NOT NULL,
  `close` decimal(24,8) NOT NULL,
  `volume` decimal(36,18) COMMENT '基础币成交量（OKX vol）',
  `quote_currency` varchar(8) NOT NULL DEFAULT 'USDT',
  `source` varchar(16) NOT NULL COMMENT 'okx；UK 含 source 预留多源',
  `collected_at` datetime(3) NOT NULL,
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_crypto_kline` (`asset_id`, `interval_minutes`, `bucket_ts`, `source`),
  CONSTRAINT `chk_crypto_kline_1` CHECK (interval_minutes IN (1,5,60,1440)),
  CONSTRAINT `chk_crypto_kline_2` CHECK (high >= low AND open > 0 AND close > 0),
  CONSTRAINT `chk_crypto_kline_3` CHECK (quote_currency IN ('USD','USDT','CNY'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='K线（CP11 Windows 侧采集写入 后端只读）；行情可视化非交易依据（成交仍用 crypto_price 快照）';

CREATE TABLE `approval_record` (

  `approval_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL,
  `approval_no` char(19) UNIQUE NOT NULL COMMENT 'APV+yyyyMMdd+8位（13.2；需求原文yyyMMdd为笔误 D4已记录）',
  `biz_type` varchar(32) NOT NULL COMMENT 'ACCOUNT_OPEN/UNLOSS/UNFREEZE/CLOSE_ACCOUNT/CREDIT_CARD/REAL_NAME_CHANGE',
  `biz_id` bigint NOT NULL COMMENT '业务对象ID（申请表或账户）',
  `apply_detail` varchar(512) COMMENT '挂失/解挂/销户/实名变更等申请数据摘要 JSON（无独立申请表的流程承载于此）',
  `applicant_id` bigint NOT NULL,
  `approver_id` bigint,
  `result` varchar(20) NOT NULL DEFAULT 'PENDING' COMMENT 'PENDING/APPROVED/REJECTED（13.1）；重复审核拒绝',
  `reason` varchar(255) COMMENT '拒绝理由/审核意见 保留（13.1）',
  `applied_at` datetime(3) NOT NULL,
  `reviewed_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_biz` (`biz_type`, `biz_id`),
  KEY `idx_approval_record_result_applied_at` (`result`, `applied_at`),
  CONSTRAINT `chk_approval_record_1` CHECK (result IN ('PENDING','APPROVED','REJECTED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='各类业务审核（7.1 approval_record）；申请:审核=1:1（7.2）；审核通过触发业务对象创建/状态变更（13.1）；审核期间账户保持LOST/FROZEN原状态';

CREATE TABLE `batch_job` (

  `job_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `public_id` char(36) UNIQUE NOT NULL COMMENT 'D4 对外标识（CP2 补齐：原设计遗漏，迁移 cp1-5.sql 同步）',
  `job_no` varchar(24) UNIQUE NOT NULL COMMENT 'JOB+yyyyMMdd+类型+4位（13.2）',
  `job_type` varchar(32) NOT NULL COMMENT 'DEPOSIT_MATURITY/DEMAND_INTEREST/CREDIT_BILL/WEALTH_MATURITY/IDEM_CLEANUP/LIMIT_RESET/FX_COLLECT/CRYPTO_COLLECT',
  `biz_date` date NOT NULL COMMENT '业务日期（BR-GEN-02）',
  `status` varchar(20) NOT NULL COMMENT 'RUNNING/SUCCESS/FAILED/PARTIAL（13.1）；PARTIAL只重试失败对象',
  `total_count` int NOT NULL DEFAULT 0,
  `success_count` int NOT NULL DEFAULT 0,
  `fail_count` int NOT NULL DEFAULT 0,
  `retry_count` smallint NOT NULL DEFAULT 0 COMMENT '最多3次（表7-11）',
  `started_at` datetime(3) NOT NULL,
  `finished_at` datetime(3),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_type_bizdate` (`job_type`, `biz_date`),
  KEY `idx_batch_job_status` (`status`),
  CONSTRAINT `chk_batch_job_1` CHECK (total_count >= 0),
  CONSTRAINT `chk_batch_job_2` CHECK (success_count >= 0),
  CONSTRAINT `chk_batch_job_3` CHECK (fail_count >= 0),
  CONSTRAINT `chk_batch_job_4` CHECK (retry_count BETWEEN 0 AND 3),
  CONSTRAINT `chk_batch_job_5` CHECK (status IN ('RUNNING','SUCCESS','FAILED','PARTIAL'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='批量任务（7.1 batch_job/DS-08）；按业务日期幂等 不可重复触发（13.1）；1万账户5分钟（NFR-PERF-06）';

CREATE TABLE `batch_job_log` (

  `log_id` bigint PRIMARY KEY AUTO_INCREMENT,
  `job_id` bigint NOT NULL,
  `object_type` varchar(32) NOT NULL COMMENT 'CONTRACT/ORDER/ACCOUNT/CARD等',
  `object_id` varchar(64) NOT NULL,
  `result` varchar(20) NOT NULL COMMENT 'SUCCESS/FAILED/SKIPPED',
  `error_message` varchar(512),
  `created_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3),
  UNIQUE KEY `uk_job_object` (`job_id`, `object_type`, `object_id`),
  CONSTRAINT `chk_batch_job_log_1` CHECK (result IN ('SUCCESS','FAILED','SKIPPED'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='任务执行明细（7.1 batch_job_log）；保留≥1年 失败留至问题关闭（7.7）';

CREATE TABLE `workday_calendar` (

  `cal_date` date PRIMARY KEY,
  `is_workday` tinyint(1) NOT NULL,
  `holiday_name` varchar(64),
  `cal_year` smallint NOT NULL,
  KEY `idx_workday_calendar_cal_year` (`cal_year`),
  CONSTRAINT `chk_workday_calendar_1` CHECK (cal_year BETWEEN 2000 AND 2100)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='工作日历（7.1 workday_calendar）；到期顺延（BR-DEP-05）与批量业务日期；信用卡还款日不顺延（BR-CARD-03）不使用本表';

CREATE TABLE `system_config` (

  `config_key` varchar(64) PRIMARY KEY COMMENT '表7-11 共13项',
  `config_value` varchar(255) NOT NULL,
  `value_type` varchar(16) NOT NULL COMMENT 'INT/DECIMAL/BOOL/DURATION/STRING',
  `value_range` varchar(64) COMMENT '可调范围（表7-11）如 10-60',
  `description` varchar(255),
  `updated_by` bigint,
  `updated_at` datetime(3) NOT NULL DEFAULT CURRENT_TIMESTAMP(3) ON UPDATE CURRENT_TIMESTAMP(3)
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='系统参数（7.1 system_config/D9存储）；不硬编码 管理员范围内调整+审计（FR-ADM-08）';


-- ---------- 外键（自 DBML Ref 生成；1:1 引用按 DBML 书写方向子表在左） ----------

ALTER TABLE `user_role` ADD CONSTRAINT `fk_user_role_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `user_role` ADD CONSTRAINT `fk_user_role_role_id` FOREIGN KEY (`role_id`) REFERENCES `role` (`role_id`);
ALTER TABLE `user_profile` ADD CONSTRAINT `fk_user_profile_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `security_credential` ADD CONSTRAINT `fk_security_credential_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `privacy_consent` ADD CONSTRAINT `fk_privacy_consent_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `user_session` ADD CONSTRAINT `fk_user_session_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `login_log` ADD CONSTRAINT `fk_login_log_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `audit_log` ADD CONSTRAINT `fk_audit_log_operator_id` FOREIGN KEY (`operator_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `bank_account` ADD CONSTRAINT `fk_bank_account_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `bank_account` ADD CONSTRAINT `fk_bank_account_currency_code` FOREIGN KEY (`currency_code`) REFERENCES `currency` (`currency_code`);
ALTER TABLE `bank_card` ADD CONSTRAINT `fk_bank_card_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `account_application` ADD CONSTRAINT `fk_account_application_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `account_application` ADD CONSTRAINT `fk_account_application_currency_code` FOREIGN KEY (`currency_code`) REFERENCES `currency` (`currency_code`);
ALTER TABLE `account_application` ADD CONSTRAINT `fk_account_application_reviewed_by` FOREIGN KEY (`reviewed_by`) REFERENCES `user` (`user_id`);
ALTER TABLE `account_status_log` ADD CONSTRAINT `fk_account_status_log_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `account_status_log` ADD CONSTRAINT `fk_account_status_log_approval_id` FOREIGN KEY (`approval_id`) REFERENCES `approval_record` (`approval_id`);
ALTER TABLE `account_status_log` ADD CONSTRAINT `fk_account_status_log_operator_id` FOREIGN KEY (`operator_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `user_limit` ADD CONSTRAINT `fk_user_limit_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `limit_change_log` ADD CONSTRAINT `fk_limit_change_log_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `limit_change_log` ADD CONSTRAINT `fk_limit_change_log_changed_by` FOREIGN KEY (`changed_by`) REFERENCES `user` (`user_id`);
ALTER TABLE `transaction` ADD CONSTRAINT `fk_transaction_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `transaction` ADD CONSTRAINT `fk_transaction_currency_code` FOREIGN KEY (`currency_code`) REFERENCES `currency` (`currency_code`);
ALTER TABLE `transaction` ADD CONSTRAINT `fk_transaction_card_id` FOREIGN KEY (`card_id`) REFERENCES `credit_card` (`card_id`);
ALTER TABLE `transaction` ADD CONSTRAINT `fk_transaction_merchant_id` FOREIGN KEY (`merchant_id`) REFERENCES `merchant` (`merchant_id`);
ALTER TABLE `account_flow` ADD CONSTRAINT `fk_account_flow_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `account_flow` ADD CONSTRAINT `fk_account_flow_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `account_flow` ADD CONSTRAINT `fk_account_flow_currency_code` FOREIGN KEY (`currency_code`) REFERENCES `currency` (`currency_code`);
ALTER TABLE `payee` ADD CONSTRAINT `fk_payee_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `reversal` ADD CONSTRAINT `fk_reversal_original_txn_id` FOREIGN KEY (`original_txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `reversal` ADD CONSTRAINT `fk_reversal_reversal_txn_id` FOREIGN KEY (`reversal_txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `reversal` ADD CONSTRAINT `fk_reversal_operator_id` FOREIGN KEY (`operator_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `idempotency_key` ADD CONSTRAINT `fk_idempotency_key_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `deposit_contract` ADD CONSTRAINT `fk_deposit_contract_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `deposit_contract` ADD CONSTRAINT `fk_deposit_contract_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `deposit_contract` ADD CONSTRAINT `fk_deposit_contract_product_id` FOREIGN KEY (`product_id`) REFERENCES `deposit_product` (`product_id`);
ALTER TABLE `interest_record` ADD CONSTRAINT `fk_interest_record_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `interest_record` ADD CONSTRAINT `fk_interest_record_contract_id` FOREIGN KEY (`contract_id`) REFERENCES `deposit_contract` (`contract_id`);
ALTER TABLE `interest_record` ADD CONSTRAINT `fk_interest_record_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `wealth_order` ADD CONSTRAINT `fk_wealth_order_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `wealth_order` ADD CONSTRAINT `fk_wealth_order_product_id` FOREIGN KEY (`product_id`) REFERENCES `wealth_product` (`product_id`);
ALTER TABLE `wealth_order` ADD CONSTRAINT `fk_wealth_order_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `wealth_order` ADD CONSTRAINT `fk_wealth_order_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `wealth_position` ADD CONSTRAINT `fk_wealth_position_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `wealth_position` ADD CONSTRAINT `fk_wealth_position_product_id` FOREIGN KEY (`product_id`) REFERENCES `wealth_product` (`product_id`);
ALTER TABLE `wealth_position` ADD CONSTRAINT `fk_wealth_position_order_id` FOREIGN KEY (`order_id`) REFERENCES `wealth_order` (`order_id`);
ALTER TABLE `wealth_income` ADD CONSTRAINT `fk_wealth_income_order_id` FOREIGN KEY (`order_id`) REFERENCES `wealth_order` (`order_id`);
ALTER TABLE `wealth_income` ADD CONSTRAINT `fk_wealth_income_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `fund_nav` ADD CONSTRAINT `fk_fund_nav_fund_id` FOREIGN KEY (`fund_id`) REFERENCES `fund` (`fund_id`);
ALTER TABLE `fund_nav` ADD CONSTRAINT `fk_fund_nav_published_by` FOREIGN KEY (`published_by`) REFERENCES `user` (`user_id`);
ALTER TABLE `fund_order` ADD CONSTRAINT `fk_fund_order_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `fund_order` ADD CONSTRAINT `fk_fund_order_fund_id` FOREIGN KEY (`fund_id`) REFERENCES `fund` (`fund_id`);
ALTER TABLE `fund_order` ADD CONSTRAINT `fk_fund_order_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `fund_order` ADD CONSTRAINT `fk_fund_order_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `fund_position` ADD CONSTRAINT `fk_fund_position_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `fund_position` ADD CONSTRAINT `fk_fund_position_fund_id` FOREIGN KEY (`fund_id`) REFERENCES `fund` (`fund_id`);
ALTER TABLE `credit_card_application` ADD CONSTRAINT `fk_credit_card_application_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `credit_card_application` ADD CONSTRAINT `fk_credit_card_application_card_product_id` FOREIGN KEY (`card_product_id`) REFERENCES `card_product` (`product_id`);
ALTER TABLE `credit_card_application` ADD CONSTRAINT `fk_credit_card_application_reviewed_by` FOREIGN KEY (`reviewed_by`) REFERENCES `user` (`user_id`);
ALTER TABLE `credit_card` ADD CONSTRAINT `fk_credit_card_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `credit_card` ADD CONSTRAINT `fk_credit_card_application_id` FOREIGN KEY (`application_id`) REFERENCES `credit_card_application` (`application_id`);
ALTER TABLE `credit_card` ADD CONSTRAINT `fk_credit_card_card_product_id` FOREIGN KEY (`card_product_id`) REFERENCES `card_product` (`product_id`);
ALTER TABLE `credit_card_bill` ADD CONSTRAINT `fk_credit_card_bill_card_id` FOREIGN KEY (`card_id`) REFERENCES `credit_card` (`card_id`);
ALTER TABLE `bill_item` ADD CONSTRAINT `fk_bill_item_bill_id` FOREIGN KEY (`bill_id`) REFERENCES `credit_card_bill` (`bill_id`);
ALTER TABLE `bill_item` ADD CONSTRAINT `fk_bill_item_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `bill_item` ADD CONSTRAINT `fk_bill_item_merchant_id` FOREIGN KEY (`merchant_id`) REFERENCES `merchant` (`merchant_id`);
ALTER TABLE `repayment` ADD CONSTRAINT `fk_repayment_card_id` FOREIGN KEY (`card_id`) REFERENCES `credit_card` (`card_id`);
ALTER TABLE `repayment` ADD CONSTRAINT `fk_repayment_bill_id` FOREIGN KEY (`bill_id`) REFERENCES `credit_card_bill` (`bill_id`);
ALTER TABLE `repayment` ADD CONSTRAINT `fk_repayment_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `repayment` ADD CONSTRAINT `fk_repayment_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `fx_rate_batch` ADD CONSTRAINT `fk_fx_rate_batch_source_id` FOREIGN KEY (`source_id`) REFERENCES `market_data_source` (`source_id`);
ALTER TABLE `fx_rate_batch` ADD CONSTRAINT `fk_fx_rate_batch_operator_id` FOREIGN KEY (`operator_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `fx_rate_batch` ADD CONSTRAINT `fk_fx_rate_batch_confirmed_by` FOREIGN KEY (`confirmed_by`) REFERENCES `user` (`user_id`);
ALTER TABLE `fx_rate_item` ADD CONSTRAINT `fk_fx_rate_item_batch_id` FOREIGN KEY (`batch_id`) REFERENCES `fx_rate_batch` (`batch_id`);
ALTER TABLE `fx_rate_item` ADD CONSTRAINT `fk_fx_rate_item_currency_code` FOREIGN KEY (`currency_code`) REFERENCES `currency` (`currency_code`);
ALTER TABLE `fx_quote` ADD CONSTRAINT `fk_fx_quote_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `fx_quote` ADD CONSTRAINT `fk_fx_quote_batch_id` FOREIGN KEY (`batch_id`) REFERENCES `fx_rate_batch` (`batch_id`);
ALTER TABLE `fx_order` ADD CONSTRAINT `fk_fx_order_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `fx_order` ADD CONSTRAINT `fk_fx_order_quote_id` FOREIGN KEY (`quote_id`) REFERENCES `fx_quote` (`quote_id`);
ALTER TABLE `fx_order` ADD CONSTRAINT `fk_fx_order_from_account_id` FOREIGN KEY (`from_account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `fx_order` ADD CONSTRAINT `fk_fx_order_to_account_id` FOREIGN KEY (`to_account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `fx_order` ADD CONSTRAINT `fk_fx_order_batch_id` FOREIGN KEY (`batch_id`) REFERENCES `fx_rate_batch` (`batch_id`);
ALTER TABLE `fx_order` ADD CONSTRAINT `fk_fx_order_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `crypto_price` ADD CONSTRAINT `fk_crypto_price_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `crypto_price` ADD CONSTRAINT `fk_crypto_price_fx_batch_id` FOREIGN KEY (`fx_batch_id`) REFERENCES `fx_rate_batch` (`batch_id`);
ALTER TABLE `crypto_position` ADD CONSTRAINT `fk_crypto_position_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `crypto_position` ADD CONSTRAINT `fk_crypto_position_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `crypto_order` ADD CONSTRAINT `fk_crypto_order_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `crypto_order` ADD CONSTRAINT `fk_crypto_order_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `crypto_order` ADD CONSTRAINT `fk_crypto_order_account_id` FOREIGN KEY (`account_id`) REFERENCES `bank_account` (`account_id`);
ALTER TABLE `crypto_order` ADD CONSTRAINT `fk_crypto_order_price_id` FOREIGN KEY (`price_id`) REFERENCES `crypto_price` (`price_id`);
ALTER TABLE `crypto_order` ADD CONSTRAINT `fk_crypto_order_txn_id` FOREIGN KEY (`txn_id`) REFERENCES `transaction` (`txn_id`);
ALTER TABLE `demo_wallet_address` ADD CONSTRAINT `fk_demo_wallet_address_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `crypto_network` ADD CONSTRAINT `fk_crypto_network_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `user_wallet_address` ADD CONSTRAINT `fk_user_wallet_address_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `user_wallet_address` ADD CONSTRAINT `fk_user_wallet_address_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `user_wallet_change` ADD CONSTRAINT `fk_user_wallet_change_user_id` FOREIGN KEY (`user_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `user_wallet_change` ADD CONSTRAINT `fk_user_wallet_change_wallet_id` FOREIGN KEY (`wallet_id`) REFERENCES `user_wallet_address` (`wallet_id`);
ALTER TABLE `user_wallet_change` ADD CONSTRAINT `fk_user_wallet_change_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `crypto_kline` ADD CONSTRAINT `fk_crypto_kline_asset_id` FOREIGN KEY (`asset_id`) REFERENCES `crypto_asset` (`asset_id`);
ALTER TABLE `approval_record` ADD CONSTRAINT `fk_approval_record_applicant_id` FOREIGN KEY (`applicant_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `approval_record` ADD CONSTRAINT `fk_approval_record_approver_id` FOREIGN KEY (`approver_id`) REFERENCES `user` (`user_id`);
ALTER TABLE `batch_job_log` ADD CONSTRAINT `fk_batch_job_log_job_id` FOREIGN KEY (`job_id`) REFERENCES `batch_job` (`job_id`);
ALTER TABLE `system_config` ADD CONSTRAINT `fk_system_config_updated_by` FOREIGN KEY (`updated_by`) REFERENCES `user` (`user_id`);
ALTER TABLE `crypto_order` ADD CONSTRAINT `fk_crypto_order_network` FOREIGN KEY (`asset_id`, `network`) REFERENCES `crypto_network` (`asset_id`, `network_code`);
ALTER TABLE `user_wallet_address` ADD CONSTRAINT `fk_user_wallet_address_network` FOREIGN KEY (`asset_id`, `network`) REFERENCES `crypto_network` (`asset_id`, `network_code`);

-- =====================================================================
-- 精修追加段：序列 / 视图 / 触发器 / 存储过程
-- 依据：需求 V1.2 §7.8（SP/触发器点名场景）、BR-DEP-02~05、BR-CARD-03、
--       BR-GEN-04/10/12、数据源预研 §3（v_usd_reference_rate 口径）
-- 说明：DELIMITER 为 mariadb 客户端指令；本段随 schema.sql 整体以 LF 执行。
--       活期利率参数 demand_deposit.annual_rate 由 seed.sql 写入 system_config
--       （BR-DEP-04 的 0.20% 在表 7-11 之外，设计补充为第 14 个参数，报告记录）。
-- =====================================================================

-- ---------- 业务编号序列（H1：并发安全取号，替代「占位符 insert→update」） ----------
-- BR-GEN-10「事务内生成、不可猜测」+ NFR-PERF-03「20 并发」：
--   编号 = 前缀 + yyyyMMdd + LPAD(NEXT VALUE FOR 序列, 位数)。序列由 MariaDB 内部加锁，
--   取号在 INSERT 之前完成，单条 INSERT 落完整编号，无占位空串、无二次 UPDATE，
--   并发资金写入不会撞 UNIQUE(txn_no)。序列非事务性（回滚不回退号），允许号码间隙，
--   需求只要求唯一不要求连续。对外资源标识仍用 public_id(UUID)，编号仅展示/对账（D4）。
--   序列取全局递增值（非按日重置），与附录 B 示例的按日语义取舍在报告注明。
--   账户号(16位机构码+序列)/卡号(19位Luhn) 的格式化与校验在应用层，序列仅提供 raw 计数。
CREATE SEQUENCE IF NOT EXISTS seq_txn  START WITH 1;   -- 交易号 TXN+yyyyMMdd+10位
CREATE SEQUENCE IF NOT EXISTS seq_app  START WITH 1;   -- 申请号 APP+yyyyMMdd+8位
CREATE SEQUENCE IF NOT EXISTS seq_dep  START WITH 1;   -- 存款合同号 DEP+yyyyMMdd+8位
CREATE SEQUENCE IF NOT EXISTS seq_wm   START WITH 1;   -- 理财订单号 WM+yyyyMMdd+8位
CREATE SEQUENCE IF NOT EXISTS seq_fd   START WITH 1;   -- 基金订单号 FD+yyyyMMdd+8位
CREATE SEQUENCE IF NOT EXISTS seq_bill START WITH 1;   -- 账单号 BILL+yyyyMM+6位
CREATE SEQUENCE IF NOT EXISTS seq_fx   START WITH 1;   -- 外汇订单号 FX+yyyyMMdd+8位
CREATE SEQUENCE IF NOT EXISTS seq_cr   START WITH 1;   -- 加密订单号 CR+yyyyMMdd+8位
CREATE SEQUENCE IF NOT EXISTS seq_apv  START WITH 1;   -- 审核号 APV+yyyyMMdd+8位
CREATE SEQUENCE IF NOT EXISTS seq_job  START WITH 1;   -- 任务号 JOB+yyyyMMdd+类型+4位
CREATE SEQUENCE IF NOT EXISTS seq_account START WITH 1; -- 账户号 raw 计数（应用层拼机构码）
CREATE SEQUENCE IF NOT EXISTS seq_card    START WITH 1; -- 卡号 raw 计数（应用层算 Luhn）

-- ---------- 视图 ----------

-- 最新有效外汇牌价批次（BR-FX-06：同一时刻仅一个 active；有效期 60 分钟由服务层按 published_at 判定）
CREATE OR REPLACE VIEW v_latest_fx_batch AS
SELECT b.batch_id, b.source_type, b.published_at, b.collected_at, b.quote_unit, b.status
FROM fx_rate_batch b
WHERE b.status = 'active'
ORDER BY b.published_at DESC
LIMIT 1;

-- 全系统唯一 USD→CNY 参考汇率口径（D5/预研§3：中行折算价，norm_conversion 已按 quote_unit 归一化）
CREATE OR REPLACE VIEW v_usd_reference_rate AS
SELECT i.currency_code,
       i.norm_conversion AS usd_cny_rate,
       i.boc_conversion  AS boc_conversion_raw,
       b.quote_unit,
       b.batch_id,
       b.published_at
FROM fx_rate_item i
JOIN fx_rate_batch b ON b.batch_id = i.batch_id
WHERE b.status = 'active' AND i.currency_code = 'USD';

-- 余额核对视图（7.4：余额=期初+收入−支出；开户初始余额 0，diff 应恒为 0）
CREATE OR REPLACE VIEW v_account_balance_check AS
SELECT a.account_id,
       a.account_no,
       a.currency_code,
       a.balance,
       IFNULL(SUM(CASE f.direction WHEN 'CREDIT' THEN f.amount ELSE -f.amount END), 0) AS flow_net,
       a.balance - IFNULL(SUM(CASE f.direction WHEN 'CREDIT' THEN f.amount ELSE -f.amount END), 0) AS diff
FROM bank_account a
LEFT JOIN account_flow f ON f.account_id = a.account_id
GROUP BY a.account_id, a.account_no, a.currency_code, a.balance;

-- 每资产最新一条加密行情（BR-CR-01：30 分钟有效期由读取方按 collected_at 判定）
CREATE OR REPLACE VIEW v_latest_crypto_price AS
SELECT p.price_id, p.asset_id, p.source, p.symbol, p.quote_currency,
       p.price, p.usd_cny_rate, p.cny_reference_price, p.market_ts, p.collected_at
FROM crypto_price p
JOIN (SELECT asset_id, MAX(price_id) AS max_id FROM crypto_price GROUP BY asset_id) m
  ON m.max_id = p.price_id;

-- ---------- 触发器 ----------

-- 账户状态变更留痕（D8：触发器保证不漏记；业务原因/审核关联由服务层同事务补充 UPDATE 或自行插行）
-- 注：active_marker 为 STORED 生成列（M3），status 变更时 DB 自动重算，唯一性无需应用维护。
DROP TRIGGER IF EXISTS trg_account_status_log;
DELIMITER $$
CREATE TRIGGER trg_account_status_log
AFTER UPDATE ON bank_account
FOR EACH ROW
BEGIN
  IF NOT (OLD.status <=> NEW.status) THEN
    INSERT INTO account_status_log(account_id, old_status, new_status, reason, approval_id, operator_id, created_at)
    VALUES (NEW.account_id, OLD.status, NEW.status, '状态变更（触发器留痕）', NULL, NULL, NOW(3));
  END IF;
END$$
DELIMITER ;

-- ---------- 存储过程 ----------

-- 1) 定期存款到期支取本息（BR-DEP-02/05；服务层仅在工作日调用，
--    顺延语义由 maturity_date <= p_biz_date 实现：顺延期间按合同利率计息至实际支付日）
DROP PROCEDURE IF EXISTS sp_settle_deposit_maturity;
DELIMITER $$
CREATE PROCEDURE sp_settle_deposit_maturity(IN p_biz_date DATE, IN p_job_id BIGINT)
MODIFIES SQL DATA
COMMENT '定期存款到期结息：单利 算头不算尾 按合同幂等（biz_key=DM:{contract}）'
BEGIN
  DECLARE v_done INT DEFAULT 0;
  DECLARE v_contract_id BIGINT;
  DECLARE v_account_id BIGINT;
  DECLARE v_user_id BIGINT;
  DECLARE v_balance DECIMAL(18,2);
  DECLARE v_principal DECIMAL(18,2);
  DECLARE v_rate DECIMAL(9,6);
  DECLARE v_start DATE;
  DECLARE v_days INT;
  DECLARE v_interest DECIMAL(18,2);
  DECLARE v_amount DECIMAL(18,2);
  DECLARE v_txn_id BIGINT;
  DECLARE v_txn_no CHAR(21);
  DECLARE cur_mat CURSOR FOR
    SELECT contract_id, account_id, user_id, principal, annual_rate_snapshot, start_date
    FROM deposit_contract
    WHERE status = 'ACTIVE' AND maturity_date <= p_biz_date
    ORDER BY contract_id;
  DECLARE CONTINUE HANDLER FOR NOT FOUND SET v_done = 1;

  OPEN cur_mat;
  loop_mat: LOOP
    FETCH cur_mat INTO v_contract_id, v_account_id, v_user_id, v_principal, v_rate, v_start;
    IF v_done = 1 THEN LEAVE loop_mat; END IF;

    -- 幂等：同一合同只支付一次（BR-DEP-05）
    IF EXISTS (SELECT 1 FROM interest_record
                WHERE biz_key = CONCAT('DM:', v_contract_id) AND status <> 'FAILED') THEN
      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'CONTRACT', CAST(v_contract_id AS CHAR), 'SKIPPED', '已结息（幂等跳过）', NOW(3));
      END IF;
      ITERATE loop_mat;
    END IF;

    -- H1：事务内先取号（序列并发安全），单条 INSERT 落完整 txn_no
    SET v_txn_no = CONCAT('TXN', DATE_FORMAT(NOW(), '%Y%m%d'), LPAD(NEXT VALUE FOR seq_txn, 10, '0'));

    BEGIN
      DECLARE EXIT HANDLER FOR SQLEXCEPTION
      BEGIN
        ROLLBACK;
        IF p_job_id IS NOT NULL THEN
          INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
          VALUES (p_job_id, 'CONTRACT', CAST(v_contract_id AS CHAR), 'FAILED', '结息异常已回滚，可重试', NOW(3));
        END IF;
      END;

      START TRANSACTION;
        -- 资金相关先锁行（BR-GEN-12）
        SELECT balance INTO v_balance FROM bank_account WHERE account_id = v_account_id FOR UPDATE;

        -- 算头不算尾：实际天数 = 支付日 − 起息日（BR-DEP-02/05）
        SET v_days = DATEDIFF(p_biz_date, v_start);
        SET v_interest = ROUND(v_principal * v_rate * v_days / 365, 2);
        SET v_amount = v_principal + v_interest;

        INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, currency_code, status,
                                  remark, txn_time, created_at)
        VALUES (UUID(), v_txn_no, v_user_id, 'DEPOSIT_OUT', v_amount, 'CNY', 'SUCCESS',
                '定期存款到期支取本息', NOW(3), NOW(3));
        SET v_txn_id = LAST_INSERT_ID();   -- 会话本地，供子记录 FK 关联，无并发问题

        INSERT INTO interest_record(biz_key, account_id, contract_id, interest_type, period_start, period_end,
                                    rate, days, interest_amount, status, txn_id, posted_at, created_at)
        VALUES (CONCAT('DM:', v_contract_id), v_account_id, v_contract_id, 'DEPOSIT_MATURITY',
                v_start, p_biz_date, v_rate, v_days, v_interest, 'POSTED', v_txn_id, NOW(3), NOW(3));

        UPDATE bank_account SET balance = balance + v_amount, updated_at = NOW(3)
         WHERE account_id = v_account_id;
        INSERT INTO account_flow(account_id, txn_id, direction, amount, currency_code, balance_after, flow_time, created_at)
        VALUES (v_account_id, v_txn_id, 'CREDIT', v_amount, 'CNY', v_balance + v_amount, NOW(3), NOW(3));

        -- L1：按 13.1 状态机两步迁移 ACTIVE→MATURED→CLOSED（自动支取即结清）
        UPDATE deposit_contract SET status = 'MATURED', updated_at = NOW(3)
         WHERE contract_id = v_contract_id;
        UPDATE deposit_contract SET status = 'CLOSED', settled_at = NOW(3), updated_at = NOW(3)
         WHERE contract_id = v_contract_id;
      COMMIT;

      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'CONTRACT', CAST(v_contract_id AS CHAR), 'SUCCESS',
                CONCAT('本息 ', v_amount, ' 元（利息 ', v_interest, '）'), NOW(3));
      END IF;
    END;
  END LOOP;
  CLOSE cur_mat;
END$$
DELIMITER ;

-- 2) 活期存款季度结息（BR-DEP-04：年利率 0.20% 按日计息，季末月 20 日结息、21 日入账，
--    仅 CNY；p_biz_date = 入账日。日积数按流水分段、以日为单位（演示级口径，报告第 6 章说明））
DROP PROCEDURE IF EXISTS sp_settle_demand_interest;
DELIMITER $$
CREATE PROCEDURE sp_settle_demand_interest(IN p_biz_date DATE, IN p_job_id BIGINT)
MODIFIES SQL DATA
COMMENT '活期季度结息：日积数×利率/365，按账户+季度幂等（biz_key=DQ:{account}:{yyyyMMdd}）'
BEGIN
  DECLARE v_done INT DEFAULT 0;
  DECLARE v_account_id BIGINT;
  DECLARE v_product DECIMAL(30,6);
  DECLARE v_user_id BIGINT;
  DECLARE v_balance DECIMAL(18,2);
  DECLARE v_rate DECIMAL(9,6);
  DECLARE v_interest DECIMAL(18,2);
  DECLARE v_txn_id BIGINT;
  DECLARE v_txn_no CHAR(21);
  DECLARE v_period_start DATE;
  DECLARE v_period_end DATE;
  DECLARE v_biz_key VARCHAR(64);
  DECLARE cur_dem CURSOR FOR
    SELECT account_id, day_product FROM tmp_demand_product ORDER BY account_id;
  DECLARE CONTINUE HANDLER FOR NOT FOUND SET v_done = 1;

  -- 结息区间 = [上季 21 日, 本季 20 日]；算头不算尾 → 计息天数 = DATEDIFF(period_end+1, period_start)
  SET v_period_end   = DATE_SUB(p_biz_date, INTERVAL 1 DAY);
  SET v_period_start = DATE_ADD(DATE_SUB(v_period_end, INTERVAL 3 MONTH), INTERVAL 1 DAY);
  SET v_rate = COALESCE(
      CAST((SELECT config_value FROM system_config WHERE config_key = 'demand_deposit.annual_rate') AS DECIMAL(9,6)),
      0.002000);

  DROP TEMPORARY TABLE IF EXISTS tmp_demand_product;
  CREATE TEMPORARY TABLE tmp_demand_product (
    account_id  BIGINT PRIMARY KEY,
    day_product DECIMAL(30,6) NOT NULL
  );

  -- 日积数 = Σ(分段余额 × 与结息区间重叠天数)；分段以流水日切分，balance_after 自当日起生效
  -- L2：仅统计未销户账户。销户须余额为 0（BR-ACC-04），销户前已积利息应在销户流程即时结清
  --     （应用层），本季度批量只处理存续账户，避免向 CLOSED 账户入账。
  INSERT INTO tmp_demand_product(account_id, day_product)
  SELECT s.account_id, SUM(s.balance_after * s.overlap_days)
  FROM (
    SELECT f.account_id,
           f.balance_after,
           GREATEST(0, DATEDIFF(
             LEAST(DATE_ADD(v_period_end, INTERVAL 1 DAY),
                   COALESCE(LEAD(DATE(f.flow_time)) OVER (PARTITION BY f.account_id
                                                          ORDER BY f.flow_time, f.flow_id),
                            DATE_ADD(v_period_end, INTERVAL 1 DAY))),
             GREATEST(DATE(f.flow_time), v_period_start)
           )) AS overlap_days
    FROM account_flow f
    JOIN bank_account a ON a.account_id = f.account_id
    WHERE a.currency_code = 'CNY' AND a.status <> 'CLOSED'
      AND DATE(f.flow_time) < DATE_ADD(v_period_end, INTERVAL 1 DAY)
  ) s
  GROUP BY s.account_id
  HAVING SUM(s.balance_after * s.overlap_days) > 0;

  OPEN cur_dem;
  loop_dem: LOOP
    FETCH cur_dem INTO v_account_id, v_product;
    IF v_done = 1 THEN LEAVE loop_dem; END IF;

    SET v_biz_key = CONCAT('DQ:', v_account_id, ':', DATE_FORMAT(v_period_end, '%Y%m%d'));
    IF EXISTS (SELECT 1 FROM interest_record WHERE biz_key = v_biz_key AND status <> 'FAILED') THEN
      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'ACCOUNT', CAST(v_account_id AS CHAR), 'SKIPPED', '本季已结息（幂等跳过）', NOW(3));
      END IF;
      ITERATE loop_dem;
    END IF;

    SET v_interest = ROUND(v_product * v_rate / 365, 2);
    IF v_interest <= 0 THEN
      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'ACCOUNT', CAST(v_account_id AS CHAR), 'SKIPPED', '计息结果为 0', NOW(3));
      END IF;
      ITERATE loop_dem;
    END IF;

    SET v_txn_no = CONCAT('TXN', DATE_FORMAT(NOW(), '%Y%m%d'), LPAD(NEXT VALUE FOR seq_txn, 10, '0'));

    BEGIN
      DECLARE EXIT HANDLER FOR SQLEXCEPTION
      BEGIN
        ROLLBACK;
        IF p_job_id IS NOT NULL THEN
          INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
          VALUES (p_job_id, 'ACCOUNT', CAST(v_account_id AS CHAR), 'FAILED', '结息异常已回滚，可重试', NOW(3));
        END IF;
      END;

      START TRANSACTION;
        SELECT user_id, balance INTO v_user_id, v_balance
        FROM bank_account WHERE account_id = v_account_id FOR UPDATE;

        INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, currency_code, status,
                                  remark, txn_time, created_at)
        VALUES (UUID(), v_txn_no, v_user_id, 'INTEREST', v_interest, 'CNY', 'SUCCESS',
                '活期存款季度结息入账', NOW(3), NOW(3));
        SET v_txn_id = LAST_INSERT_ID();

        -- L4：days 此处填整段周期天数（展示用）；实际计息按上面按日加权日积数，二者口径不同已注明
        INSERT INTO interest_record(biz_key, account_id, contract_id, interest_type, period_start, period_end,
                                    rate, days, interest_amount, status, txn_id, posted_at, created_at)
        VALUES (v_biz_key, v_account_id, NULL, 'DEMAND_QUARTERLY', v_period_start, v_period_end, v_rate,
                DATEDIFF(DATE_ADD(v_period_end, INTERVAL 1 DAY), v_period_start),
                v_interest, 'POSTED', v_txn_id, NOW(3), NOW(3));

        UPDATE bank_account SET balance = balance + v_interest, updated_at = NOW(3)
         WHERE account_id = v_account_id;
        INSERT INTO account_flow(account_id, txn_id, direction, amount, currency_code, balance_after, flow_time, created_at)
        VALUES (v_account_id, v_txn_id, 'CREDIT', v_interest, 'CNY', v_balance + v_interest, NOW(3), NOW(3));
      COMMIT;

      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'ACCOUNT', CAST(v_account_id AS CHAR), 'SUCCESS',
                CONCAT('利息 ', v_interest, ' 元'), NOW(3));
      END IF;
    END;
  END LOOP;
  CLOSE cur_dem;
  DROP TEMPORARY TABLE IF EXISTS tmp_demand_product;
END$$
DELIMITER ;

-- 3) 信用卡月度账单汇总（BR-CARD-03：账单周期上月 6 日~本月 5 日，账单日=卡 bill_day，
--    到期还款日=卡 due_day（默认 25 日，不顺延）；按卡+账期幂等）
DROP PROCEDURE IF EXISTS sp_generate_credit_card_bill;
DELIMITER $$
CREATE PROCEDURE sp_generate_credit_card_bill(IN p_biz_date DATE, IN p_job_id BIGINT)
MODIFIES SQL DATA
COMMENT '信用卡账单生成：汇总上一周期未出账成功消费，按卡+账期幂等'
BEGIN
  DECLARE v_done INT DEFAULT 0;
  DECLARE v_card_id BIGINT;
  DECLARE v_due_day TINYINT;
  DECLARE v_cnt INT;
  DECLARE v_sum DECIMAL(18,2);
  DECLARE v_bill_id BIGINT;
  DECLARE v_bill_no CHAR(16);
  DECLARE v_period_start DATE;
  DECLARE v_period_label CHAR(6);
  DECLARE cur_card CURSOR FOR
    SELECT card_id, due_day FROM credit_card
    WHERE status <> 'CLOSED' AND bill_day = DAY(p_biz_date)
    ORDER BY card_id;
  DECLARE CONTINUE HANDLER FOR NOT FOUND SET v_done = 1;

  SET v_period_start = DATE_ADD(DATE_SUB(p_biz_date, INTERVAL 1 MONTH), INTERVAL 1 DAY); -- 上月6日
  SET v_period_label = DATE_FORMAT(p_biz_date, '%Y%m');

  OPEN cur_card;
  loop_card: LOOP
    FETCH cur_card INTO v_card_id, v_due_day;
    IF v_done = 1 THEN LEAVE loop_card; END IF;

    -- 幂等：同卡同账期只生成一次
    IF EXISTS (SELECT 1 FROM credit_card_bill WHERE card_id = v_card_id AND bill_period = v_period_label) THEN
      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'CARD', CAST(v_card_id AS CHAR), 'SKIPPED', '本期账单已存在（幂等跳过）', NOW(3));
      END IF;
      ITERATE loop_card;
    END IF;

    SELECT COUNT(*), IFNULL(SUM(t.amount), 0) INTO v_cnt, v_sum
    FROM `transaction` t
    WHERE t.card_id = v_card_id AND t.txn_type = 'CARD_PAY' AND t.status = 'SUCCESS'
      AND t.txn_time >= TIMESTAMP(v_period_start)
      AND t.txn_time <  DATE_ADD(TIMESTAMP(p_biz_date), INTERVAL 1 DAY)
      AND NOT EXISTS (SELECT 1 FROM bill_item bi WHERE bi.txn_id = t.txn_id);

    IF v_cnt = 0 THEN
      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'CARD', CAST(v_card_id AS CHAR), 'SKIPPED', '本期无未出账消费', NOW(3));
      END IF;
      ITERATE loop_card;
    END IF;

    -- H1：先取号再单条 INSERT（M1 已保证 CARD_PAY 必有 merchant_id）
    SET v_bill_no = CONCAT('BILL', v_period_label, LPAD(NEXT VALUE FOR seq_bill, 6, '0'));

    BEGIN
      DECLARE EXIT HANDLER FOR SQLEXCEPTION
      BEGIN
        ROLLBACK;
        IF p_job_id IS NOT NULL THEN
          INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
          VALUES (p_job_id, 'CARD', CAST(v_card_id AS CHAR), 'FAILED', '账单生成异常已回滚，可重试', NOW(3));
        END IF;
      END;

      START TRANSACTION;
        INSERT INTO credit_card_bill(public_id, bill_no, card_id, bill_period, period_start, period_end,
                                     bill_amount, paid_amount, unpaid_amount, due_date, status,
                                     generated_at, created_at, updated_at)
        VALUES (UUID(), v_bill_no, v_card_id, v_period_label,
                v_period_start, p_biz_date, v_sum, 0, v_sum,
                DATE_ADD(DATE_SUB(p_biz_date, INTERVAL DAY(p_biz_date) - 1 DAY), INTERVAL v_due_day - 1 DAY),
                'UNPAID', NOW(3), NOW(3), NOW(3));
        SET v_bill_id = LAST_INSERT_ID();

        INSERT INTO bill_item(bill_id, txn_id, merchant_id, merchant_name_snapshot, amount, posted_at, created_at)
        SELECT v_bill_id, t.txn_id, t.merchant_id, COALESCE(t.counterparty_snapshot, '未知商户'),
               t.amount, t.txn_time, NOW(3)
        FROM `transaction` t
        WHERE t.card_id = v_card_id AND t.txn_type = 'CARD_PAY' AND t.status = 'SUCCESS'
          AND t.txn_time >= TIMESTAMP(v_period_start)
          AND t.txn_time <  DATE_ADD(TIMESTAMP(p_biz_date), INTERVAL 1 DAY)
          AND NOT EXISTS (SELECT 1 FROM bill_item bi WHERE bi.txn_id = t.txn_id);
      COMMIT;

      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'CARD', CAST(v_card_id AS CHAR), 'SUCCESS',
                CONCAT(v_cnt, ' 笔消费，账单金额 ', v_sum), NOW(3));
      END IF;
    END;
  END LOOP;
  CLOSE cur_card;
END$$
DELIMITER ;

-- 4) 幂等记录过期清理（BR-GEN-04/表7-11：保留 24 小时；D10：物理清理为「不物理删除」的需求明示例外）
DROP PROCEDURE IF EXISTS sp_cleanup_idempotency;
DELIMITER $$
CREATE PROCEDURE sp_cleanup_idempotency(IN p_job_id BIGINT)
MODIFIES SQL DATA
COMMENT '清理过期幂等记录并写任务日志'
BEGIN
  DECLARE v_rows INT DEFAULT 0;
  DELETE FROM idempotency_key WHERE expires_at < NOW(3);
  SET v_rows = ROW_COUNT();
  IF p_job_id IS NOT NULL THEN
    INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
    VALUES (p_job_id, 'IDEM_BATCH', '-', 'SUCCESS', CONCAT('清理过期幂等记录 ', v_rows, ' 条'), NOW(3));
  END IF;
  -- CP9 修复：去掉末尾 SELECT 结果集（CALL 多响应致 Drogon 连接 bad optional access FATAL）；
  -- 清理条数已写 batch_job_log，调用方从日志读取
END$$
DELIMITER ;

-- 5) 理财到期批量本息兑付（CP3/C2；与迁移 cp1-5.sql 同源）
DROP PROCEDURE IF EXISTS sp_settle_wealth_maturity;
DELIMITER $$
CREATE PROCEDURE sp_settle_wealth_maturity(IN p_biz_date DATE, IN p_job_id BIGINT)
MODIFIES SQL DATA
COMMENT '理财到期批量：本息入账 收益wealth_income PAID 订单REDEEMED 持仓SETTLED；按订单幂等'
BEGIN
  DECLARE v_done INT DEFAULT 0;
  DECLARE v_order_id BIGINT;
  DECLARE v_account_id BIGINT;
  DECLARE v_user_id BIGINT;
  DECLARE v_balance DECIMAL(18,2);
  DECLARE v_principal DECIMAL(18,2);
  DECLARE v_yield DECIMAL(9,6);
  DECLARE v_start DATE;
  DECLARE v_days INT;
  DECLARE v_income DECIMAL(18,2);
  DECLARE v_amount DECIMAL(18,2);
  DECLARE v_txn_id BIGINT;
  DECLARE v_txn_no CHAR(21);
  DECLARE cur_wm CURSOR FOR
    SELECT order_id, account_id, user_id, amount, annual_yield_snapshot, start_date
    FROM wealth_order
    WHERE status = 'CONFIRMED' AND maturity_date <= p_biz_date
    ORDER BY order_id;
  DECLARE CONTINUE HANDLER FOR NOT FOUND SET v_done = 1;

  OPEN cur_wm;
  loop_wm: LOOP
    FETCH cur_wm INTO v_order_id, v_account_id, v_user_id, v_principal, v_yield, v_start;
    IF v_done = 1 THEN LEAVE loop_wm; END IF;

    -- 幂等：同订单只支付一次（wealth_income UK(order_id, accrual_date) + 状态双保险）
    IF EXISTS (SELECT 1 FROM wealth_income
                WHERE order_id = v_order_id AND status = 'PAID') THEN
      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'ORDER', CAST(v_order_id AS CHAR), 'SKIPPED', '已兑付（幂等跳过）', NOW(3));
      END IF;
      ITERATE loop_wm;
    END IF;

    SET v_txn_no = CONCAT('TXN', DATE_FORMAT(NOW(), '%Y%m%d'), LPAD(NEXT VALUE FOR seq_txn, 10, '0'));

    BEGIN
      DECLARE EXIT HANDLER FOR SQLEXCEPTION
      BEGIN
        ROLLBACK;
        IF p_job_id IS NOT NULL THEN
          INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
          VALUES (p_job_id, 'ORDER', CAST(v_order_id AS CHAR), 'FAILED', '兑付异常已回滚，可重试', NOW(3));
        END IF;
      END;

      START TRANSACTION;
        SELECT balance INTO v_balance FROM bank_account WHERE account_id = v_account_id FOR UPDATE;

        -- 实际天数 = 业务日期 − 起息日（算头不算尾；顺延期间照付）
        SET v_days = DATEDIFF(p_biz_date, v_start);
        SET v_income = ROUND(v_principal * v_yield * v_days / 365, 2);
        SET v_amount = v_principal + v_income;

        INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, currency_code, status,
                                  biz_order_no, remark, txn_time, created_at)
        SELECT UUID(), v_txn_no, v_user_id, 'WM_REDEEM', v_amount, 'CNY', 'SUCCESS',
               o.order_no, '理财到期本息兑付', NOW(3), NOW(3)
        FROM wealth_order o WHERE o.order_id = v_order_id;
        SET v_txn_id = LAST_INSERT_ID();

        -- 收益四舍五入为 0 的极小额订单：本息只付本金，不造 0.01 假收益（CHECK amount>0）
        IF v_income > 0 THEN
          INSERT INTO wealth_income(order_id, accrual_date, amount, status, txn_id, paid_at, created_at)
          VALUES (v_order_id, p_biz_date, v_income, 'PAID', v_txn_id, NOW(3), NOW(3));
        END IF;

        UPDATE bank_account SET balance = balance + v_amount, updated_at = NOW(3)
         WHERE account_id = v_account_id;
        INSERT INTO account_flow(account_id, txn_id, direction, amount, currency_code, balance_after, flow_time, created_at)
        VALUES (v_account_id, v_txn_id, 'CREDIT', v_amount, 'CNY', v_balance + v_amount, NOW(3), NOW(3));

        UPDATE wealth_order SET status = 'MATURED', actual_income = v_income, updated_at = NOW(3)
         WHERE order_id = v_order_id;
        UPDATE wealth_order SET status = 'REDEEMED', updated_at = NOW(3)
         WHERE order_id = v_order_id;
        UPDATE wealth_position SET status = 'SETTLED', updated_at = NOW(3)
         WHERE order_id = v_order_id;
      COMMIT;

      IF p_job_id IS NOT NULL THEN
        INSERT INTO batch_job_log(job_id, object_type, object_id, result, error_message, created_at)
        VALUES (p_job_id, 'ORDER', CAST(v_order_id AS CHAR), 'SUCCESS',
                CONCAT('本息 ', v_amount, ' 元（收益 ', v_income, '）'), NOW(3));
      END IF;
    END;
  END LOOP;
  CLOSE cur_wm;
END$$
DELIMITER ;