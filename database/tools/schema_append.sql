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