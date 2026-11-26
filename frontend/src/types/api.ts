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

// ---- B4 认证扩展 / 安全中心 / 管理端 ----

export interface RegisterResult {
  public_id: string;
  username: string;
}

export interface SessionItem {
  public_id: string;
  endpoint: Endpoint;
  ip_address: string;
  device_info: string;
  created_at: string;
  last_active_at: string;
  expires_at: string;
  is_current: boolean;
}

export interface ProfileSecurity {
  has_trade_password: boolean;
  trade_locked_until: string | null;
  login_password_updated_at: string | null;
}

/** GET /profile 完整响应（B4 扩展安全状态与实名状态） */
export interface ProfileFull extends Profile {
  created_at: string;
  id_card: string | null; // 脱敏；seed 占位密文为 null
  realname_status: 'VERIFIED' | 'CHANGE_PENDING';
  security: ProfileSecurity;
}

export interface PrivacyConsent {
  current_version: string;
  policy_text: string;
  consents: { policy_version: string; consented_at: string }[];
}

export interface AdminUserItem {
  public_id: string;
  username: string;
  real_name: string;
  phone: string;
  status: string;
  must_change_password: boolean;
  created_at: string;
  last_login_at: string | null;
}

export interface AuditLogItem {
  action_type: string;
  object_type: string;
  object_id: string;
  before_value: string;
  after_value: string;
  result: 'SUCCESS' | 'FAILED';
  ip_address: string;
  operator_username: string;
  created_at: string;
}

// ---- B5 账户/卡/申请/审核 ----

export interface AccountApplicationItem {
  public_id: string;
  application_no: string;
  currency_code: string;
  status: 'PENDING' | 'APPROVED' | 'REJECTED' | 'CANCELLED';
  reject_reason: string;
  applied_at: string;
  reviewed_at: string | null;
}

export interface CardItem {
  public_id: string;
  card_no: string;
  status: string;
  issued_at: string;
  account_public_id: string;
  account_no: string;
  currency_code: string;
  account_status: string;
}

export interface AccountDetail extends AccountItem {
  card: { public_id: string; card_no: string; status: string } | null;
  pending_approvals: string[];
}

export type ApprovalBizType =
  | 'ACCOUNT_OPEN'
  | 'UNLOSS'
  | 'UNFREEZE'
  | 'CLOSE_ACCOUNT'
  | 'CREDIT_CARD'
  | 'REAL_NAME_CHANGE';

export interface ApprovalItem {
  public_id: string;
  approval_no: string;
  biz_type: ApprovalBizType;
  result: 'PENDING' | 'APPROVED' | 'REJECTED';
  reason: string;
  apply_detail: string;
  applicant_username: string;
  applied_at: string;
  reviewed_at: string | null;
}

export interface ApprovalDetail extends ApprovalItem {
  business?: {
    application_public_id?: string;
    application_no?: string;
    application_status?: string;
    account_public_id?: string;
    account_no?: string;
    account_status?: string;
    currency_code?: string;
  };
}

export interface AdminAccountItem extends AccountItem {
  username: string;
  user_public_id: string;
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

// ---------------------------------------------------------------------
// B6 资金引擎 Part1（接口清单 §3.5 / §4.1 / §6.6）
// ---------------------------------------------------------------------

/** 收款账户校验回显（全部脱敏） */
export interface RecipientInfo {
  exists: boolean;
  account_no_masked?: string;
  payee_name?: string;
  currency_code?: string;
  status?: string;
}

/** POST /transfers 响应（幂等回放返回同一对象） */
export interface TransferResult {
  public_id: string;
  txn_no: string;
  amount: Decimal;
  currency_code: string;
  status: string;
  counterparty_masked: string;
  txn_time: string;
  balance_after: Decimal;
}

export interface TransactionItem {
  public_id: string;
  txn_no: string;
  txn_type: string;
  amount: Decimal;
  currency_code: string;
  status: string;
  counterparty_snapshot: string;
  remark: string;
  txn_time: string;
}

/** 交易详情/回单：含借贷双流水（只追加不改不删） */
export interface TransactionDetail extends TransactionItem {
  flows: {
    direction: 'DEBIT' | 'CREDIT';
    amount: Decimal;
    currency_code: string;
    balance_after: Decimal;
    account_public_id: string;
    account_no_masked: string;
    flow_time: string;
  }[];
}
