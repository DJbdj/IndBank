-- =====================================================================
-- IndBank 初始化数据（seed / 演示数据）
-- 依据：需求 V1.2 表 7-12 初始化清单 + 表 7-11 系统参数（13 项）+ 表 4-8 限额默认值
--       设计补充：第 14 个参数 demand_deposit.annual_rate（BR-DEP-04 活期 0.20%）
--                 演示基准行情（fx_rate_batch/item、crypto_price），使视图与兑换/统计可演示
-- 运行：在空库 schema.sql 之后导入（bash scripts/wsl/db-reset.sh 自动按序执行）。
--       本脚本假定空表；重复执行请先 db-reset 重建。
-- 演示凭据（真实 bcrypt，rounds=12；B3 实现校验后即可登录）：
--       管理员 admin / Admin@12345（首登强制改密 must_change_password=1）
--       演示用户 demo_a、demo_b / Demo@12345；交易密码 Trade@12345
-- 说明：id_card_cipher 为演示占位密文（真实 AES-GCM 加密在 B3 应用层，密钥经环境变量注入，D2）；
--       id_card_bidx = SHA2(证件号,256) 盲索引支撑唯一约束。证件号为虚构演示值。
-- =====================================================================
USE `indbank`;
SET NAMES utf8mb4;

-- ---------- 币种（6，表 7-12）----------
INSERT INTO currency (currency_code, currency_name_cn, currency_name_en, decimal_places, is_active, sort_order) VALUES
('CNY','人民币','Chinese Yuan',2,1,1),
('USD','美元','US Dollar',2,1,2),
('EUR','欧元','Euro',2,1,3),
('JPY','日元','Japanese Yen',0,1,4),
('GBP','英镑','Pound Sterling',2,1,5),
('HKD','港币','HK Dollar',2,1,6);

-- ---------- 角色（RBAC，3.1）----------
INSERT INTO role (role_id, role_code, role_name, status) VALUES
(1,'USER','普通用户','ACTIVE'),
(2,'ADMIN','后台管理员','ACTIVE');

-- ---------- 系统参数（表 7-11 共 13 项 + 设计补充 1 项）----------
INSERT INTO system_config (config_key, config_value, value_type, value_range, description) VALUES
('session_idle_timeout','30','INT','10-60','会话空闲超时（分钟），FR-AUTH-08'),
('session_absolute_ttl','12','INT','1-24','会话绝对有效期（小时），FR-AUTH-08'),
('login_fail_threshold','5','INT','3-10','登录失败锁定阈值（次），FR-AUTH-02'),
('login_lock_duration','15','INT','5-60','登录锁定时长（分钟），FR-AUTH-02'),
('trade_pwd_lock','5/30','STRING','固定','交易密码错误锁定（次/分钟），FR-AUTH-06'),
('login_env_guard_enabled','1','INT','0-1','登录环境异常检测开关（1开启/0关闭）'),
('login_sms_ttl_seconds','300','INT','60-600','登录模拟手机验证码有效期（秒）'),
('login_sms_max_fails','3','INT','1-5','登录模拟手机验证码最大失败次数'),
('admin_env_auto_freeze','0','INT','0-1','管理端 IP+UA 双变是否自动冻结（默认0防唯一管理员自锁）'),
('fx_quote_ttl','60','INT','30-120','外汇报价有效期（秒），BR-FX-03'),
('fx_rate_ttl','60','INT','固定','外汇行情有效期（分钟）——CP10 起口径改为「当日发布即有效」，本参数不再参与判定（保留备查），BR-FX-06'),
('crypto_price_ttl','60','INT','10-60','加密行情有效期（分钟），BR-CR-01'),
('rate_volatility_threshold','5','INT','1-10','行情异常波动阈值（%），BR-FX-07'),
('idempotency_ttl','24','INT','1-72','幂等键保留时长（小时），BR-GEN-04'),
('page_size','20/100','STRING','固定','分页默认/最大条数，FR-SYS-03'),
('demo_deposit_limit','50000/50000','STRING','0-50000','模拟存入单笔/日累计（元），FR-ACCT-11'),
('batch_retry_max','3','INT','1-5','批量任务重试次数，FR-SYS-06'),
('demand_deposit.annual_rate','0.002000','DECIMAL','0-1','活期存款年利率（BR-DEP-04，设计补充第14项）');

-- ---------- 交易限额配置（4 类，表 4-8）----------
INSERT INTO limit_config (txn_type, per_txn_default, per_txn_max, daily_default, daily_max, is_enabled) VALUES
('TRANSFER',50000.00,500000.00,200000.00,1000000.00,1),
('PAYMENT',20000.00,100000.00,50000.00,200000.00,1),
('FX',50000.00,200000.00,200000.00,500000.00,1),
('CRYPTO_BUY',20000.00,100000.00,50000.00,200000.00,1);

-- ---------- 用户（管理员 1 + 演示用户 2，表 7-12）----------
INSERT INTO `user` (user_id, public_id, username, real_name, id_card_cipher, id_card_bidx, phone, status, must_change_password) VALUES
(1, UUID(), 'admin',  '系统管理员', UNHEX(SHA2('cipher:110101199001010011',256)), SHA2('110101199001010011',256), '13800000000', 'ACTIVE', 1),
(2, UUID(), 'demo_a', '演示用户甲', UNHEX(SHA2('cipher:110101199202020022',256)), SHA2('110101199202020022',256), '13800000001', 'ACTIVE', 0),
(3, UUID(), 'demo_b', '演示用户乙', UNHEX(SHA2('cipher:110101199303030033',256)), SHA2('110101199303030033',256), '13800000002', 'ACTIVE', 0);

-- ---------- 安全凭据（登录/交易密码，真实 bcrypt）----------
INSERT INTO security_credential (user_id, credential_type, credential_hash, fail_count) VALUES
(1,'LOGIN','$2b$12$ax0MAe.DzwqvnQ1zB2xDBO/lQjY1ko1.PHnCuppHh.UBTgqCm.aQ2',0),
(2,'LOGIN','$2b$12$QB6nS11gDhYudaCl5oizZukGNGvsFgj16aE7OLqQ30NlUvatEHNvC',0),
(2,'TRADE','$2b$12$w8j3Jm0TI2B0X4MFidqLPuz/bAQ/PmCz5DnBFBFRGYTra.cfO3OUS',0),
(3,'LOGIN','$2b$12$QB6nS11gDhYudaCl5oizZukGNGvsFgj16aE7OLqQ30NlUvatEHNvC',0),
(3,'TRADE','$2b$12$w8j3Jm0TI2B0X4MFidqLPuz/bAQ/PmCz5DnBFBFRGYTra.cfO3OUS',0);

-- ---------- 用户角色 / 资料 ----------
INSERT INTO user_role (user_id, role_id, assigned_at) VALUES (1,2,NOW(3)),(2,1,NOW(3)),(3,1,NOW(3));
INSERT INTO user_profile (user_id, email, address, occupation) VALUES
(1,'admin@indbank.demo','北京市西城区金融街','银行工作人员'),
(2,'demo_a@indbank.demo','北京市海淀区','企业职员'),
(3,'demo_b@indbank.demo','上海市浦东新区','个体经营');

-- ---------- 存款产品（5，表 7-12；利率为演示值，24月=1.75% 对应 DI-14 示例）----------
INSERT INTO deposit_product (product_id, public_id, product_name, term_months, annual_rate, min_amount, currency_code, status) VALUES
(1,UUID(),'整存整取3个月',3,0.011000,1000.00,'CNY','ACTIVE'),
(2,UUID(),'整存整取6个月',6,0.013000,1000.00,'CNY','ACTIVE'),
(3,UUID(),'整存整取12个月',12,0.015000,1000.00,'CNY','ACTIVE'),
(4,UUID(),'整存整取24个月',24,0.017500,1000.00,'CNY','ACTIVE'),
(5,UUID(),'整存整取36个月',36,0.020000,1000.00,'CNY','ACTIVE');

-- ---------- 理财产品（4，R1–R3，30/90/180/365天；365天=3.5% 对应 BR-WM-02 示例）----------
INSERT INTO wealth_product (product_id, public_id, product_name, risk_level, term_days, annual_yield, min_amount, early_redeem_enabled, status) VALUES
(1,UUID(),'稳健理财30天','R1',30,0.020000,1000.00,0,'ON_SALE'),
(2,UUID(),'平衡理财90天','R2',90,0.028000,1000.00,0,'ON_SALE'),
(3,UUID(),'进取理财180天','R2',180,0.032000,1000.00,0,'ON_SALE'),
(4,UUID(),'长期理财365天','R3',365,0.035000,10000.00,0,'ON_SALE');

-- ---------- 基金（5，表 7-12）----------
INSERT INTO fund (fund_id, fund_code, fund_name, fund_type, risk_level, status) VALUES
(1,'000001','华夏成长混合','混合型','R3','ACTIVE'),
(2,'000002','易方达蓝筹股票','股票型','R4','ACTIVE'),
(3,'000003','招商中证白酒指数','指数型','R4','ACTIVE'),
(4,'000004','博时信用债券','债券型','R2','ACTIVE'),
(5,'000005','天弘余额宝货币','货币型','R1','ACTIVE');

-- ---------- 基金净值（5×90 交易日=450，近 90 个交易日，确定性正弦波动，演示值）----------
INSERT INTO fund_nav (fund_id, nav_date, unit_nav, published_by, published_at, created_at)
WITH RECURSIVE bd AS (
  SELECT CAST('2026-11-20' AS DATE) AS d, 1 AS n
  UNION ALL
  SELECT DATE_SUB(d, INTERVAL (CASE WEEKDAY(DATE_SUB(d, INTERVAL 1 DAY)) WHEN 6 THEN 3 WHEN 5 THEN 2 ELSE 1 END) DAY), n+1
  FROM bd WHERE n < 90
),
fb AS (
  SELECT fund_id, CASE fund_id WHEN 1 THEN 1.2 WHEN 2 THEN 1.5 WHEN 3 THEN 2.0 WHEN 4 THEN 1.1 ELSE 1.0 END AS base_nav
  FROM fund
)
SELECT fb.fund_id, bd.d,
       ROUND(fb.base_nav + 0.05*fb.fund_id*SIN(bd.n/8.0 + fb.fund_id*1.3), 6),
       1, NOW(3), NOW(3)
FROM bd CROSS JOIN fb;

-- ---------- 模拟商户（10，表 7-12；public_id D4，CP1 补齐）----------
INSERT INTO merchant (merchant_id, public_id, merchant_name, category, status) VALUES
(1,UUID(),'示例餐饮A','餐饮','ACTIVE'),
(2,UUID(),'示例餐饮B','餐饮','ACTIVE'),
(3,UUID(),'示例零售A','零售','ACTIVE'),
(4,UUID(),'示例零售B','零售','ACTIVE'),
(5,UUID(),'示例交通A','交通','ACTIVE'),
(6,UUID(),'示例交通B','交通','ACTIVE'),
(7,UUID(),'示例娱乐A','娱乐','ACTIVE'),
(8,UUID(),'示例生活A','生活','ACTIVE'),
(9,UUID(),'示例生活B','生活','ACTIVE'),
(10,UUID(),'示例商超A','零售','ACTIVE');

-- ---------- 工作日历（2025–2027，周一至周五工作日；CP2 到期顺延 BR-DEP-05 依据。
--            法定节假日演示口径未含，实践报告注明；与迁移 cp1-5.sql 同源）----------
INSERT IGNORE INTO workday_calendar (cal_date, is_workday, holiday_name, cal_year)
WITH RECURSIVE d AS (
  SELECT CAST('2025-01-01' AS DATE) AS dt
  UNION ALL
  SELECT DATE_ADD(dt, INTERVAL 1 DAY) FROM d WHERE dt < '2027-12-31'
)
SELECT dt, WEEKDAY(dt) < 5, NULL, YEAR(dt) FROM d;

-- ---------- 信用卡产品（2，普卡/金卡，表 7-12；额度范围 BR-CARD-01）----------
INSERT INTO card_product (product_id, public_id, product_name, card_level, credit_limit_min, credit_limit_max, annual_fee_rule, status) VALUES
(1,UUID(),'标准普卡','STANDARD',5000.00,20000.00,'首年免年费，当年刷卡6次免次年年费','ACTIVE'),
(2,UUID(),'尊享金卡','GOLD',10000.00,50000.00,'年费200元，可用积分兑换','ACTIVE');

-- ---------- 加密资产（2，BTC/ETH，表 7-12）----------
INSERT INTO crypto_asset (asset_id, asset_code, asset_name, display_decimals, is_active, sort_order) VALUES
(1,'BTC','比特币',8,1,1),
(2,'ETH','以太坊',8,1,2);

-- ---------- 交易链字典（CP11；资产-链映射，订单/用户钱包按链引用）----------
INSERT INTO crypto_network (network_id, asset_id, network_code, network_name, address_format, explorer_url_template, sort_order) VALUES
(1,1,'Bitcoin','比特币主网','BTC_BASE58_BECH32','https://www.blockchain.com/btc/address/{addr}',1),
(2,2,'Ethereum','以太坊主网','EVM_HEX','https://etherscan.io/address/{addr}',2);

-- ---------- 演示钱包地址（2，仅公开地址展示，无私钥，BR-CR-05）----------
INSERT INTO demo_wallet_address (address_id, asset_id, network, address, label, explorer_url_template, status) VALUES
(1,1,'Bitcoin','1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa','BTC 演示地址（仅展示，无私钥）','https://www.blockchain.com/btc/address/{addr}','ACTIVE'),
(2,2,'Ethereum','0x0000000000000000000000000000000000000000','ETH 演示地址（仅展示）','https://etherscan.io/address/{addr}','ACTIVE');

-- ---------- 行情来源登记（3）----------
INSERT INTO market_data_source (source_id, source_name, source_type, url, status) VALUES
(1,'中国银行外汇牌价','FX','https://www.boc.cn/sourcedb/whpj/','ACTIVE'),
(2,'CoinGecko','CRYPTO','https://api.coingecko.com/api/v3/simple/price','ACTIVE'),
(3,'OKX','CRYPTO','https://www.okx.com/api/v5/market/ticker','ACTIVE');

-- ---------- 演示基准外汇牌价（1 个 active 批次，manual；使 v_usd_reference_rate 可用）----------
INSERT INTO fx_rate_batch (batch_id, source_id, source_type, published_at, collected_at, quote_unit, status, need_confirm, operator_id, remark) VALUES
(1,1,'manual','2026-11-20 09:30:00',NOW(3),100,'active',0,1,'演示基准牌价（seed，非实时；正式由采集任务发布）');

-- 牌价明细（每 100 外币源值 + 归一化值；USD 中行折算价 671.91/100=6.7191，预研实测口径）
INSERT INTO fx_rate_item (batch_id, currency_code, currency_cn_name, spot_buy, cash_buy, spot_sell, cash_sell, boc_conversion, norm_spot_buy, norm_spot_sell, norm_conversion) VALUES
(1,'USD','美元',670.50000000,665.00000000,673.30000000,673.30000000,671.91000000,6.70500000,6.73300000,6.71910000),
(1,'EUR','欧元',780.00000000,774.00000000,786.00000000,786.00000000,783.00000000,7.80000000,7.86000000,7.83000000),
(1,'JPY','日元',4.15000000,4.12000000,4.18000000,4.18000000,4.16480000,0.04150000,0.04180000,0.04164800),
(1,'GBP','英镑',900.00000000,893.00000000,907.00000000,907.00000000,903.50000000,9.00000000,9.07000000,9.03500000),
(1,'HKD','港币',85.50000000,84.90000000,86.10000000,86.10000000,85.80000000,0.85500000,0.86100000,0.85800000);

-- ---------- 演示加密行情（BTC/ETH；USD 价 + 中行折算价折 CNY，BR-CR-06 可追溯）----------
INSERT INTO crypto_price (asset_id, source, symbol, quote_currency, price, usd_cny_rate, fx_batch_id, cny_reference_price, market_ts, collected_at) VALUES
(1,'coingecko','bitcoin','USD',73632.00000000,6.71910000,1,494740.77120000,'2026-11-20 10:00:00',NOW(3)),
(2,'coingecko','ethereum','USD',3850.50000000,6.71910000,1,25871.89455000,'2026-11-20 10:00:00',NOW(3));
