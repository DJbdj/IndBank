import { describe, expect, it } from 'vitest';
import { formatAmount, formatDecimal, formatDateTime } from '@/utils/format';
import { maskCardNo, maskIdCard, maskName, maskPhone } from '@/utils/mask';
import { idempotencyKey } from '@/services/http';

/**
 * B3 底座纯函数测试：金额格式化（字符串精度）、脱敏规则（与后端 Mask.h 同源）、
 * 幂等键形态（CHAR(36) UUID）。
 */
describe('formatDecimal（纯字符串，不经浮点）', () => {
  it('千分位 + 补零到固定小数位', () => {
    expect(formatDecimal('1234567.8')).toBe('1,234,567.80');
    expect(formatDecimal('0')).toBe('0.00');
    expect(formatDecimal('10000.00')).toBe('10,000.00');
  });

  it('16 位整数超出 Number.MAX_SAFE_INTEGER 仍精确', () => {
    expect(formatDecimal('1234567890123456.78')).toBe('1,234,567,890,123,456.78');
    expect(formatDecimal('9999999999999999.99')).toBe('9,999,999,999,999,999.99');
  });

  it('负数与超长小数不静默截断', () => {
    expect(formatDecimal('-1234.5')).toBe('-1,234.50');
    expect(formatDecimal('1.23456789', 8)).toBe('1.23456789');
    expect(formatDecimal('1.23456789', 2)).toBe('1.23456789');
  });

  it('非法输入原样返回（防御）', () => {
    expect(formatDecimal('abc')).toBe('abc');
    expect(formatDecimal('')).toBe('');
  });

  it('金额币种展示：CNY 前缀符号，其余后缀代码', () => {
    expect(formatAmount('1234.5', 'CNY')).toBe('¥1,234.50');
    expect(formatAmount('1234.5', 'USD')).toBe('1,234.50 USD');
    expect(formatAmount('1234', 'JPY', 0)).toBe('1,234 JPY');
  });

  it('日期时间空值占位', () => {
    expect(formatDateTime(null)).toBe('—');
    expect(formatDateTime('2026-11-23 10:00:00')).toBe('2026-11-23 10:00:00');
  });
});

describe('脱敏规则（与后端 common/Mask.h 同源）', () => {
  it('卡号/账号：前 4 后 4，中间按 4 位分组', () => {
    expect(maskCardNo('6222021234561234')).toBe('6222 **** **** 1234');
    expect(maskCardNo('12345678')).toBe('1234 5678');
    expect(maskCardNo('1234567')).toBe('*******');
  });

  it('手机号：138****5678', () => {
    expect(maskPhone('13800000001')).toBe('138****0001');
  });

  it('姓名按 Unicode 字符打星', () => {
    expect(maskName('张三')).toBe('张*');
    expect(maskName('李逸凡')).toBe('李**');
    expect(maskName('欧阳娜娜')).toBe('欧***');
  });

  it('身份证：前 6 + ******** + 后 4', () => {
    expect(maskIdCard('110101199202020022')).toBe('110101********0022');
  });
});

describe('idempotencyKey（DI-16 CHAR(36) UUID）', () => {
  it('形态为 36 位 UUID 且两次生成不重复', () => {
    const a = idempotencyKey();
    const b = idempotencyKey();
    expect(a).toMatch(/^[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}$/i);
    expect(a.length).toBe(36);
    expect(a).not.toBe(b);
  });
});