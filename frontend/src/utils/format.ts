import type { Decimal } from '@/types/api';

/**
 * 金额/数值展示格式化（B3 公共底座，AGENTS §4）。
 * ⚠️ 全部为纯字符串操作，绝不 parseFloat 后运算：
 * DECIMAL(18,2) 的 16 位整数部分超出 Number.MAX_SAFE_INTEGER，
 * 浮点中转会丢精度。运算一律由后端 SQL 完成，前端只负责展示。
 */

const DECIMAL_RE = /^(-?)(\d+)(?:\.(\d+))?$/;

/**
 * 千分位 + 固定小数位展示。
 * - 小数位不足 scale 时补零；超出时原样保留（不静默截断真实精度）。
 * - 非法输入原样返回（后端已保证形态，此处仅防御）。
 */
export function formatDecimal(value: Decimal, scale = 2): string {
  const m = DECIMAL_RE.exec(value.trim());
  if (!m) return value;
  const [, sign, int, frac = ''] = m;
  const grouped = int.replace(/\B(?=(\d{3})+(?!\d))/g, ',');
  if (scale <= 0) return `${sign}${grouped}`;
  const fracFixed = frac.length >= scale ? frac : frac.padEnd(scale, '0');
  return `${sign}${grouped}.${fracFixed}`;
}

const CURRENCY_SYMBOL: Record<string, string> = { CNY: '¥' };

/** 金额展示：CNY 前缀 ¥，其余币种后缀代码（避免 JPY/USD 符号歧义） */
export function formatAmount(value: Decimal, currency = 'CNY', scale = 2): string {
  const n = formatDecimal(value, scale);
  const symbol = CURRENCY_SYMBOL[currency];
  if (symbol) return `${symbol}${n}`;
  return `${n} ${currency}`;
}

/** 日期时间展示：后端统一 'YYYY-MM-DD HH:mm:ss'（Asia/Shanghai），空值给占位 */
export function formatDateTime(value: string | null | undefined): string {
  return value && value.length > 0 ? value : '—';
}