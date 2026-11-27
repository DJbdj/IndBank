/**
 * 利率/年化展示（CP2 起公共 helper，AGENTS §4：纯字符串运算，禁止浮点）。
 * 后端利率为 Decimal(9,6) 字符串（如 "0.015000"），展示为百分比 "1.5%"。
 * 实现：小数点右移两位（×100）后去除尾零；非法输入原样返回。
 */
export function ratePercent(rate: string): string {
  const m = /^(\d+)(?:\.(\d+))?$/.exec(rate.trim());
  if (!m) return rate;
  const [, int, frac = ''] = m;
  const digits = int + frac;
  const pointAt = int.length + 2;
  const padded = pointAt > digits.length ? digits.padEnd(pointAt, '0') : digits;
  const whole = padded.slice(0, pointAt).replace(/^0+(?=\d)/, '') || '0';
  const rest = padded.slice(pointAt).replace(/0+$/, '');
  return rest ? `${whole}.${rest}%` : `${whole}%`;
}