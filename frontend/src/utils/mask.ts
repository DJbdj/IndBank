/**
 * 脱敏展示（B3 公共底座，报告 8.5 表 8-9）。
 * 规则与后端 backend/common/Mask.h 同源，两端不得各自漂移：
 *   卡号/账号  6222 **** **** 1234（前 4 后 4，中间按 4 位分组）
 *   手机号     138****5678
 *   姓名       张* / 张**（按 Unicode 字符，不是字节）
 *   身份证号   前 6 + ******** + 后 4
 * 后端列表/详情接口已返回脱敏值；本模块用于前端兜底与本地展示值，
 * 完整值只能来自专用 reveal 接口（B5，交易密码 + 审计）。
 */

export function maskCardNo(no: string): string {
  if (no.length < 8) return '*'.repeat(no.length);
  const mid = no.length - 8;
  let out = no.slice(0, 4);
  for (let i = 0; i < mid; i += 4) out += ' ****';
  return `${out} ${no.slice(-4)}`;
}

export function maskPhone(p: string): string {
  if (p.length !== 11) {
    if (p.length <= 4) return '*'.repeat(p.length);
    return '*'.repeat(p.length - 4) + p.slice(-4);
  }
  return `${p.slice(0, 3)}****${p.slice(7)}`;
}

export function maskName(n: string): string {
  const chars = Array.from(n);
  if (chars.length === 0) return '';
  return chars[0] + '*'.repeat(chars.length - 1);
}

export function maskIdCard(id: string): string {
  if (id.length < 11) return '*'.repeat(id.length);
  return `${id.slice(0, 6)}********${id.slice(-4)}`;
}