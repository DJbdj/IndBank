-- =====================================================================
-- CP1–CP5 迁移（2026-11-26）：
--   1) workday_calendar 补数（2025–2027，周末休；BR-DEP-05 到期顺延依据）
--   2) merchant.public_id（D4：对外 UUID；原表仅内部主键，设计遗漏补齐）
--   3) sp_settle_wealth_maturity（C2 理财到期批量本息入账；与 SP4 同框架：
--      按订单幂等 wealth_income UK + 状态筛选，逐单独立事务 + batch_job_log）
-- 幂等可重复执行（IF NOT EXISTS / INSERT IGNORE / CREATE OR REPLACE）。
-- 同步维护于 database/schema.sql 与 seed.sql（重建路径一致性）。
-- =====================================================================
USE `indbank`;
SET NAMES utf8mb4;

-- ---------- 1) 工作日历 2025–2027（周一至周五工作日；法定节假日演示口径未含，报告注明） ----------
INSERT IGNORE INTO workday_calendar (cal_date, is_workday, holiday_name, cal_year)
WITH RECURSIVE d AS (
  SELECT CAST('2025-01-01' AS DATE) AS dt
  UNION ALL
  SELECT DATE_ADD(dt, INTERVAL 1 DAY) FROM d WHERE dt < '2027-12-31'
)
SELECT dt, WEEKDAY(dt) < 5, NULL, YEAR(dt) FROM d;

-- ---------- 2) merchant.public_id（D4 补齐；存量行回填 UUID） ----------
SET @col := (SELECT COUNT(*) FROM information_schema.COLUMNS
             WHERE TABLE_SCHEMA = 'indbank' AND TABLE_NAME = 'merchant' AND COLUMN_NAME = 'public_id');
SET @sql := IF(@col = 0,
  'ALTER TABLE merchant ADD COLUMN public_id CHAR(36) NULL AFTER merchant_id',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
UPDATE merchant SET public_id = UUID() WHERE public_id IS NULL;
SET @sql := IF(@col = 0,
  'ALTER TABLE merchant MODIFY public_id CHAR(36) NOT NULL, ADD UNIQUE KEY uk_merchant_public_id (public_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 2b) batch_job.public_id（D4 补齐：接口路径 {id} 须为对外 UUID） ----------
SET @col2 := (SELECT COUNT(*) FROM information_schema.COLUMNS
              WHERE TABLE_SCHEMA = 'indbank' AND TABLE_NAME = 'batch_job' AND COLUMN_NAME = 'public_id');
SET @sql := IF(@col2 = 0,
  'ALTER TABLE batch_job ADD COLUMN public_id CHAR(36) NULL AFTER job_id',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
UPDATE batch_job SET public_id = UUID() WHERE public_id IS NULL;
SET @sql := IF(@col2 = 0,
  'ALTER TABLE batch_job MODIFY public_id CHAR(36) NOT NULL, ADD UNIQUE KEY uk_batch_job_public_id (public_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 2c) 产品表 public_id（D4 补齐：deposit_product/wealth_product/card_product） ----------
-- fund 已有对外唯一 fund_code，不另加列（登记于接口清单 §6.7）。
SET @sql := IF((SELECT COUNT(*) FROM information_schema.COLUMNS
                WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='deposit_product' AND COLUMN_NAME='public_id')=0,
  'ALTER TABLE deposit_product ADD COLUMN public_id CHAR(36) NULL AFTER product_id', 'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
UPDATE deposit_product SET public_id = UUID() WHERE public_id IS NULL;
SET @sql := IF((SELECT COUNT(*) FROM information_schema.STATISTICS
                WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='deposit_product' AND INDEX_NAME='uk_deposit_product_public_id')=0,
  'ALTER TABLE deposit_product MODIFY public_id CHAR(36) NOT NULL, ADD UNIQUE KEY uk_deposit_product_public_id (public_id)', 'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

SET @sql := IF((SELECT COUNT(*) FROM information_schema.COLUMNS
                WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='wealth_product' AND COLUMN_NAME='public_id')=0,
  'ALTER TABLE wealth_product ADD COLUMN public_id CHAR(36) NULL AFTER product_id', 'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
UPDATE wealth_product SET public_id = UUID() WHERE public_id IS NULL;
SET @sql := IF((SELECT COUNT(*) FROM information_schema.STATISTICS
                WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='wealth_product' AND INDEX_NAME='uk_wealth_product_public_id')=0,
  'ALTER TABLE wealth_product MODIFY public_id CHAR(36) NOT NULL, ADD UNIQUE KEY uk_wealth_product_public_id (public_id)', 'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

SET @sql := IF((SELECT COUNT(*) FROM information_schema.COLUMNS
                WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='card_product' AND COLUMN_NAME='public_id')=0,
  'ALTER TABLE card_product ADD COLUMN public_id CHAR(36) NULL AFTER product_id', 'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;
UPDATE card_product SET public_id = UUID() WHERE public_id IS NULL;
SET @sql := IF((SELECT COUNT(*) FROM information_schema.STATISTICS
                WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='card_product' AND INDEX_NAME='uk_card_product_public_id')=0,
  'ALTER TABLE card_product MODIFY public_id CHAR(36) NOT NULL, ADD UNIQUE KEY uk_card_product_public_id (public_id)', 'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

-- ---------- 3) 理财到期批量（BR-WM-02/03：单利 算头不算尾；本息分列；按订单幂等） ----------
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