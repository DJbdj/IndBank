-- =====================================================================
-- CP11 加密货币扩展迁移（2026-11-28）：
--   1) crypto_network 交易链字典（资产-链映射；订单/用户钱包按链引用）
--   2) crypto_order.network 加列（历史回填默认链→NOT NULL+复合 FK）
--   3) user_wallet_address 用户自有钱包（地址仅审核通过时变更）
--   4) user_wallet_change 钱包添加/修改申请（每次申请新行，规避
--      approval_record uk_biz；STORED 生成列 UK 兜底在途唯一）
--   5) crypto_kline K线 OHLC（Windows 侧 OKX 采集写入，后端只读；UTC 桶）
-- 幂等可重复执行（IF NOT EXISTS / INSERT IGNORE / information_schema 守卫）。
-- 同步维护于 database/schema.sql 与 seed.sql（重建路径一致性）。
-- 执行：sudo mariadb indbank < database/migrations/cp11-crypto.sql（root；
--       bank_app 无 DDL 权限。bank_app 为库级 DML 授权，新表无需 GRANT）。
-- =====================================================================
USE `indbank`;
SET NAMES utf8mb4;

-- ---------- 1) 交易链字典 ----------
CREATE TABLE IF NOT EXISTS `crypto_network` (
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

INSERT IGNORE INTO crypto_network (asset_id, network_code, network_name, address_format, explorer_url_template, sort_order)
SELECT asset_id, 'Bitcoin', '比特币主网', 'BTC_BASE58_BECH32', 'https://www.blockchain.com/btc/address/{addr}', 1
FROM crypto_asset WHERE asset_code = 'BTC';
INSERT IGNORE INTO crypto_network (asset_id, network_code, network_name, address_format, explorer_url_template, sort_order)
SELECT asset_id, 'Ethereum', '以太坊主网', 'EVM_HEX', 'https://etherscan.io/address/{addr}', 2
FROM crypto_asset WHERE asset_code = 'ETH';

SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='crypto_network' AND CONSTRAINT_NAME='fk_crypto_network_asset_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE crypto_network ADD CONSTRAINT fk_crypto_network_asset_id FOREIGN KEY (asset_id) REFERENCES crypto_asset (asset_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 2) crypto_order.network（三段幂等：加 NULL 列→回填→NOT NULL+FK） ----------
SET @col := (SELECT COUNT(*) FROM information_schema.COLUMNS
             WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='crypto_order' AND COLUMN_NAME='network');
SET @sql := IF(@col = 0,
  'ALTER TABLE crypto_order ADD COLUMN network varchar(32) NULL COMMENT ''交易链（CP11；引用 crypto_network.network_code）'' AFTER asset_id',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

UPDATE crypto_order o
JOIN crypto_network n ON n.asset_id = o.asset_id
SET o.network = n.network_code
WHERE o.network IS NULL;

SET @sql := IF(@col = 0,
  'ALTER TABLE crypto_order MODIFY network varchar(32) NOT NULL COMMENT ''交易链（CP11；引用 crypto_network.network_code）''',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='crypto_order' AND CONSTRAINT_NAME='fk_crypto_order_network');
SET @sql := IF(@fk = 0,
  'ALTER TABLE crypto_order ADD CONSTRAINT fk_crypto_order_network FOREIGN KEY (asset_id, network) REFERENCES crypto_network (asset_id, network_code)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 3) 用户自有钱包 ----------
CREATE TABLE IF NOT EXISTS `user_wallet_address` (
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

SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='user_wallet_address' AND CONSTRAINT_NAME='fk_user_wallet_address_user_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE user_wallet_address ADD CONSTRAINT fk_user_wallet_address_user_id FOREIGN KEY (user_id) REFERENCES `user` (user_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='user_wallet_address' AND CONSTRAINT_NAME='fk_user_wallet_address_asset_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE user_wallet_address ADD CONSTRAINT fk_user_wallet_address_asset_id FOREIGN KEY (asset_id) REFERENCES crypto_asset (asset_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='user_wallet_address' AND CONSTRAINT_NAME='fk_user_wallet_address_network');
SET @sql := IF(@fk = 0,
  'ALTER TABLE user_wallet_address ADD CONSTRAINT fk_user_wallet_address_network FOREIGN KEY (asset_id, network) REFERENCES crypto_network (asset_id, network_code)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 4) 钱包添加/修改申请（每次申请新行→approval_record.biz_id 全新，规避 uk_biz） ----------
CREATE TABLE IF NOT EXISTS `user_wallet_change` (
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

SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='user_wallet_change' AND CONSTRAINT_NAME='fk_user_wallet_change_user_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE user_wallet_change ADD CONSTRAINT fk_user_wallet_change_user_id FOREIGN KEY (user_id) REFERENCES `user` (user_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='user_wallet_change' AND CONSTRAINT_NAME='fk_user_wallet_change_wallet_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE user_wallet_change ADD CONSTRAINT fk_user_wallet_change_wallet_id FOREIGN KEY (wallet_id) REFERENCES user_wallet_address (wallet_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='user_wallet_change' AND CONSTRAINT_NAME='fk_user_wallet_change_asset_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE user_wallet_change ADD CONSTRAINT fk_user_wallet_change_asset_id FOREIGN KEY (asset_id) REFERENCES crypto_asset (asset_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 5) K线 OHLC（Windows 侧 OKX 采集写入；UTC 桶口径） ----------
CREATE TABLE IF NOT EXISTS `crypto_kline` (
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

SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='crypto_kline' AND CONSTRAINT_NAME='fk_crypto_kline_asset_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE crypto_kline ADD CONSTRAINT fk_crypto_kline_asset_id FOREIGN KEY (asset_id) REFERENCES crypto_asset (asset_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 验证 ----------
SELECT COUNT(*) AS cp11_tables FROM information_schema.TABLES
WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME IN ('crypto_network','user_wallet_address','user_wallet_change','crypto_kline');
SELECT COUNT(*) AS order_network_col FROM information_schema.COLUMNS
WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='crypto_order' AND COLUMN_NAME='network';
SELECT COUNT(*) AS network_seed FROM crypto_network;
SELECT COUNT(*) AS order_network_null FROM crypto_order WHERE network IS NULL;