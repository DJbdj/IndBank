/**
 * 后端统一响应体。与 C++ 侧 bank::ok() / bank::fail() 严格对应。
 * code === 0 表示成功；非 0 为业务错误码（5 位，见 docs/接口清单.md）。
 */
export interface ApiEnvelope<T = unknown> {
  code: number;
  message: string;
  data: T;
}

/**
 * 分页结果统一结构（组件验收表第 6 项：列表支持分页、筛选、排序）。
 * 字段名与 docs/接口清单.md §1 严格一致：list / total / page / size。
 */
export interface PageResult<T> {
  list: T[];
  total: number;
  page: number;
  size: number;
}

/** 分页查询入参（接口清单 §1：page 默认 1，size 默认 20、最大 100） */
export interface PageQuery {
  page?: number;
  size?: number;
}

/** B0 环境自检探针返回 */
export interface DbProbe {
  ok: number;
  ver: string;
  db: string;
  ts: string;
}

/**
 * ⚠️ 全局约定：金额、汇率、利率、加密资产数量一律用 string 传输。
 * 规划要求"金额、汇率和加密资产数量在接口中使用十进制字符串；
 * 前端不使用普通浮点计算结果作为最终成交依据"。
 * 现在写成 number，B6 资金引擎会全量返工。
 */
export type Decimal = string;

// ---------------------------------------------------------------------
// B3 认证/会话/最小闭环接口类型（字段名 snake_case，与接口清单 §4 同源）
// ---------------------------------------------------------------------

export type Endpoint = 'USER' | 'ADMIN';

/** 登录响应与 /profile 共用的用户信息（全部脱敏值） */
export interface SessionUser {
  public_id: string;
  username: string;
  real_name: string; // 已脱敏：李*凡
  phone: string; // 已脱敏：138****0001
  must_change_password: boolean;
  role: Endpoint;
}

export interface LoginResult {
  user: SessionUser;
  session: {
    public_id: string;
    endpoint: Endpoint;
    expires_in: number; // 绝对有效期（秒）
    idle_timeout: number; // 空闲超时（秒）
  };
}

export interface Profile extends SessionUser {
  status: string;
  last_login_at: string | null;
  email: string;
  address: string;
  occupation: string;
}

export interface LoginLogItem {
  username_attempt: string;
  login_type: Endpoint;
  ip_address: string;
  device_info: string;
  result: 'SUCCESS' | 'FAILED';
  fail_reason: string;
  created_at: string;
}

export interface AccountItem {
  public_id: string;
  account_no: string; // 已脱敏：6222 **** **** 1234
  currency_code: string;
  balance: Decimal;
  frozen_amount: Decimal;
  available_amount: Decimal; // 后端 SQL 计算（balance - frozen_amount）
  status: string;
  account_alias: string;
  is_default: boolean;
  opened_at: string;
}
