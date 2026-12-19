-- =====================================================================
-- CP13 登录环境异常风控与模拟手机验证码迁移：
--   1) login_challenge 表：新 IP 或新 User-Agent 触发模拟短信验证码二次校验
--      （5 分钟有效、单次消费、最多错 3 次、绑定原请求 IP 与 UA 指纹）。
--   2) system_config 新增参数：
--      - login_env_guard_enabled（默认 1 开启）
--      - login_sms_ttl_seconds（默认 300 秒）
--      - login_sms_max_fails（默认 3 次）
--      - admin_env_auto_freeze（默认 0，管理端双变走短信校验防唯一管理员自锁）
-- 幂等可重复执行（IF NOT EXISTS / INSERT IGNORE / information_schema 守卫）。
-- 执行：sudo mariadb indbank < database/migrations/cp13-login-risk.sql
-- =====================================================================
USE `indbank`;
SET NAMES utf8mb4;

CREATE TABLE IF NOT EXISTS `login_challenge` (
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
  CONSTRAINT `chk_login_challenge_2` CHECK (reason IN ('NEW_IP','NEW_UA','NEW_IP_AND_UA'))
) ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_unicode_ci COMMENT='异常登录环境模拟手机验证码挑战（CP13）';

SET @fk := (SELECT COUNT(*) FROM information_schema.KEY_COLUMN_USAGE
            WHERE TABLE_SCHEMA='indbank' AND TABLE_NAME='login_challenge' AND CONSTRAINT_NAME='fk_login_challenge_user_id');
SET @sql := IF(@fk = 0,
  'ALTER TABLE login_challenge ADD CONSTRAINT fk_login_challenge_user_id FOREIGN KEY (user_id) REFERENCES `user` (user_id)',
  'SELECT 1');
PREPARE s FROM @sql; EXECUTE s; DEALLOCATE PREPARE s;

INSERT IGNORE INTO system_config (config_key, config_value, value_type, value_range, description) VALUES
('login_env_guard_enabled','1','INT','0-1','登录环境异常检测开关（1开启/0关闭）'),
('login_sms_ttl_seconds','300','INT','60-600','登录模拟手机验证码有效期（秒）'),
('login_sms_max_fails','3','INT','1-5','登录模拟手机验证码最大失败次数'),
('admin_env_auto_freeze','0','INT','0-1','管理端 IP+UA 双变是否自动冻结（默认0防唯一管理员自锁）');
