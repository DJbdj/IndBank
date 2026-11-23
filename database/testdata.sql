-- =====================================================================
-- IndBank 测试数据生成（testdata / 性能与功能测试数据，与演示 seed 分离，需求 11.4）
-- 依据：需求 V1.2 表 7-2 数据量估算（用户 1000 / 账户 2000 / 交易 20 万级 / 流水同量级 /
--       登录日志 10 万 / 审计 5 万）。以「单账户存入/消费」批量造数，转账双腿流水由功能演示覆盖。
-- 实现：纯集合式（递归 CTE + 窗口函数算运行余额），不建存储过程/临时表，
--       故 bank_app（仅 DML+EXECUTE）即可运行，亦兼容 root；比逐行循环快。
--       txn↔flow 用 transaction.remark='test:{account_id}:{k}' 唯一标记关联。
-- 运行：schema.sql + seed.sql 之后导入（db-reset.sh 自动按序）。假定测试用户区段(>=1001)为空。
-- 缩放：会话变量 @nu（测试用户数，默认 1000）、@tpu（每用户交易数，默认 200）。
--       快速验证：先 SET @nu=20; SET @tpu=10; 再 source。全量：直接 source（≈20 万交易）。
-- 一致性：每账户 k=0 注入初始资金 100 万，balance_after=运行累加（窗口），
--         末笔余额回写 bank_account.balance，故 v_account_balance_check.diff 恒 0、余额>=0。
-- 测试用户密码统一 Demo@12345（真实 bcrypt）；user_id 从 1001 起，避开 seed 的 1–3。
-- =====================================================================
USE `indbank`;
SET NAMES utf8mb4;
SET SESSION max_recursive_iterations = 1000000;   -- MariaDB 递归 CTE 上限（非 MySQL 的 cte_max_recursion_depth）
SET @nu  = IFNULL(@nu, 1000);
SET @tpu = IFNULL(@tpu, 200);

-- ---------- 测试用户（@nu 个，user_id 1001..）----------
INSERT INTO `user`(user_id, public_id, username, real_name, id_card_cipher, id_card_bidx, phone, status, must_change_password)
WITH RECURSIVE s AS (SELECT 1 n UNION ALL SELECT n+1 FROM s WHERE n < @nu)
SELECT 1000+n, UUID(), CONCAT('test_u', LPAD(n,6,'0')), CONCAT('测试用户', n),
       UNHEX(SHA2(CONCAT('tc', n),256)), SHA2(CONCAT('test-id-', n),256),
       CONCAT('139', LPAD(n,8,'0')), 'ACTIVE', 0
FROM s;

INSERT INTO security_credential(user_id, credential_type, credential_hash, fail_count)
SELECT user_id, 'LOGIN', '$2b$12$QB6nS11gDhYudaCl5oizZukGNGvsFgj16aE7OLqQ30NlUvatEHNvC', 0
FROM `user` WHERE user_id >= 1001;

INSERT INTO user_role(user_id, role_id, assigned_at)
SELECT user_id, 1, NOW(3) FROM `user` WHERE user_id >= 1001;

-- ---------- 账户（每用户 CNY+USD 各 1 → 2×@nu）----------
INSERT INTO bank_account(public_id, account_no, user_id, currency_code, balance, frozen_amount, status, opened_at)
SELECT UUID(), CONCAT('6222', LPAD(user_id,12,'0')), user_id, 'CNY', 0, 0, 'ACTIVE', NOW(3)
FROM `user` WHERE user_id >= 1001;

INSERT INTO bank_account(public_id, account_no, user_id, currency_code, balance, frozen_amount, status, opened_at)
SELECT UUID(), CONCAT('6223', LPAD(user_id,12,'0')), user_id, 'USD', 0, 0, 'ACTIVE', NOW(3)
FROM `user` WHERE user_id >= 1001;

-- ---------- 借记卡（每 CNY 账户 1 张）----------
INSERT INTO bank_card(public_id, card_no, account_id, status, issued_at)
SELECT UUID(), CONCAT('622200', LPAD(account_id,13,'0')), account_id, 'ACTIVE', NOW(3)
FROM bank_account WHERE currency_code='CNY' AND user_id >= 1001;

-- ---------- 交易主记录（每 CNY 账户 k=0..@tpu；k=0 为初始资金）----------
INSERT INTO `transaction`(public_id, txn_no, user_id, txn_type, amount, currency_code, merchant_id, status, remark, txn_time)
WITH RECURSIVE ks AS (SELECT 0 k UNION ALL SELECT k+1 FROM ks WHERE k < @tpu),
plan AS (
  SELECT a.account_id, a.user_id, ks.k,
         IF(ks.k=0, 'DEMO_DEPOSIT', IF(ks.k % 2 = 1, 'DEMO_DEPOSIT', 'PAYMENT')) AS txn_type,
         IF(ks.k=0, 1000000.00, ROUND(10 + (ks.k*37 % 990), 2)) AS amount
  FROM bank_account a CROSS JOIN ks
  WHERE a.currency_code='CNY' AND a.user_id >= 1001
)
SELECT UUID(), CONCAT('TXN', DATE_FORMAT(NOW(),'%Y%m%d'), LPAD(NEXT VALUE FOR seq_txn,10,'0')),
       user_id, txn_type, amount, 'CNY', IF(txn_type='PAYMENT', (k % 10)+1, NULL), 'SUCCESS',
       CONCAT('test:', account_id, ':', k), NOW(3)
FROM plan;

-- ---------- 账户流水（窗口算运行余额；按 remark 标记关联交易取 txn_id）----------
INSERT INTO account_flow(account_id, txn_id, direction, amount, currency_code, balance_after, flow_time)
WITH RECURSIVE ks AS (SELECT 0 k UNION ALL SELECT k+1 FROM ks WHERE k < @tpu),
plan AS (
  SELECT a.account_id, ks.k,
         IF(ks.k=0, 'DEMO_DEPOSIT', IF(ks.k % 2 = 1, 'DEMO_DEPOSIT', 'PAYMENT')) AS txn_type,
         IF(ks.k=0, 1000000.00, ROUND(10 + (ks.k*37 % 990), 2)) AS amount,
         IF(ks.k=0, 'CREDIT', IF(ks.k % 2 = 1, 'CREDIT', 'DEBIT')) AS direction,
         IF(ks.k=0, 1000000.00, IF(ks.k % 2 = 1, ROUND(10 + (ks.k*37 % 990), 2), -ROUND(10 + (ks.k*37 % 990), 2))) AS signed_amt
  FROM bank_account a CROSS JOIN ks
  WHERE a.currency_code='CNY' AND a.user_id >= 1001
),
bal AS (
  SELECT plan.*, SUM(signed_amt) OVER (PARTITION BY account_id ORDER BY k ROWS UNBOUNDED PRECEDING) AS balance_after
  FROM plan
)
SELECT b.account_id, t.txn_id, b.direction, b.amount, 'CNY', b.balance_after, NOW(3)
FROM bal b JOIN `transaction` t ON t.remark = CONCAT('test:', b.account_id, ':', b.k)
ORDER BY b.account_id, b.k;

-- ---------- 回写账户末笔余额（k=@tpu 的流水 balance_after）----------
UPDATE bank_account a
JOIN `transaction` t ON t.remark = CONCAT('test:', a.account_id, ':', @tpu)
JOIN account_flow f ON f.txn_id = t.txn_id
SET a.balance = f.balance_after
WHERE a.user_id >= 1001 AND a.currency_code='CNY';

-- ---------- 登录日志（每用户 100 条 → 10 万，表 7-2）----------
INSERT INTO login_log(user_id, username_attempt, login_type, ip_address, result, created_at)
WITH RECURSIVE s AS (SELECT 1 n UNION ALL SELECT n+1 FROM s WHERE n < 100)
SELECT u.user_id, u.username, 'USER', CONCAT('10.0.', LPAD(s.n,3,'0'), '.1'), 'SUCCESS', NOW(3)
FROM `user` u CROSS JOIN s WHERE u.user_id >= 1001;

-- ---------- 审计日志（每用户 50 条 → 5 万，表 7-2）----------
INSERT INTO audit_log(operator_id, operator_role, action_type, object_type, object_id, result, created_at)
WITH RECURSIVE s AS (SELECT 1 n UNION ALL SELECT n+1 FROM s WHERE n < 50)
SELECT u.user_id, 'USER', 'LOGIN', 'user', CAST(u.user_id AS CHAR), 'SUCCESS', NOW(3)
FROM `user` u CROSS JOIN s WHERE u.user_id >= 1001;
