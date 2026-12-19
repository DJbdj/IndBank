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

/** 异常登录环境（新 IP / 新 UA）触发的模拟手机验证码二次校验响应 */
export interface LoginChallengeResult {
  challenge_required: true;
  challenge_id: string;
  reason: 'NEW_IP' | 'NEW_UA' | 'NEW_IP_AND_UA';
  masked_phone: string;
  expires_in: number;
  mock_sms_code?: string;
}

export type LoginResponse = LoginResult | LoginChallengeResult;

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
  | 'REAL_NAME_CHANGE'
  | 'WALLET_CHANGE';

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
    // CREDIT_CARD（CP4）
    product_name?: string;
    card_level?: string;
    occupation?: string;
    annual_income?: Decimal;
    credit_limit_min?: Decimal;
    credit_limit_max?: Decimal;
    approved_limit?: Decimal | null;
    // WALLET_CHANGE（CP11）
    change_type?: 'ADD' | 'MODIFY';
    asset_code?: string;
    network?: string;
    old_address?: string | null;
    new_address?: string;
    label?: string | null;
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
// ---------------------------------------------------------------------
// CP1 资金引擎 Part2（接口清单 §3.3 / §3.4 / §3.5 / §6.7）
// ---------------------------------------------------------------------

/** POST /accounts/{id}/simulated-deposit 响应 */
export interface DemoDepositResult {
  public_id: string;
  txn_no: string;
  amount: Decimal;
  currency_code: string;
  status: string;
  txn_time: string;
  balance_after: Decimal;
}

export interface MerchantItem {
  public_id: string;
  merchant_name: string;
  category: string;
}

export interface AdminMerchantItem extends MerchantItem {
  status: string;
  created_at: string;
}

/** POST /payments 响应（DEBIT 通道带 balance_after；CREDIT 通道带 available_limit） */
export interface PaymentResult {
  public_id: string;
  txn_no: string;
  channel: 'DEBIT' | 'CREDIT';
  amount: Decimal;
  currency_code: string;
  status: string;
  merchant_name: string;
  txn_time: string;
  balance_after?: Decimal;
  available_limit?: Decimal;
}

export interface LimitItem {
  txn_type: string;
  per_txn_limit: Decimal;
  daily_limit: Decimal;
  per_txn_max: Decimal;
  daily_max: Decimal;
  used_today: Decimal;
  is_enabled: boolean;
}

export interface LimitUsageItem {
  txn_type: string;
  daily_limit: Decimal;
  used_today: Decimal;
  remaining_today: Decimal;
}

export interface AdminLimitConfigItem {
  txn_type: string;
  per_txn_default: Decimal;
  per_txn_max: Decimal;
  daily_default: Decimal;
  daily_max: Decimal;
  is_enabled: boolean;
  updated_at: string;
}

// ---------------------------------------------------------------------
// CP2 存款 + 业务日批（接口清单 §3.6 / §3.13 / §6.8）
// ---------------------------------------------------------------------

export interface DepositProductItem {
  public_id: string;
  product_name: string;
  term_months: number;
  annual_rate: Decimal;
  min_amount: Decimal;
  currency_code: string;
}

export interface AdminDepositProductItem extends DepositProductItem {
  status: string;
  created_at: string;
}

export interface DepositOpenResult {
  public_id: string;
  contract_no: string;
  txn_no: string;
  product_name: string;
  principal: Decimal;
  annual_rate: Decimal;
  term_months: number;
  start_date: string;
  maturity_date: string;
  status: string;
  balance_after: Decimal;
  txn_time: string;
}

export interface DepositContractItem {
  public_id: string;
  contract_no: string;
  product_name: string;
  principal: Decimal;
  annual_rate: Decimal;
  term_months: number;
  start_date: string;
  maturity_date: string;
  expected_interest: Decimal;
  status: string;
  account_no_masked: string;
  created_at: string;
}

export interface DepositWithdrawResult {
  public_id: string;
  contract_no: string;
  txn_no: string;
  principal: Decimal;
  interest: Decimal;
  amount: Decimal;
  rate: Decimal;
  days: number;
  status: string;
  balance_after: Decimal;
  txn_time: string;
}

export interface InterestRecordItem {
  interest_type: string;
  period_start: string;
  period_end: string;
  rate: Decimal;
  days: number;
  interest_amount: Decimal;
  status: string;
  posted_at: string | null;
}

export interface BatchJobItem {
  public_id: string;
  job_no: string;
  job_type: string;
  biz_date: string;
  status: 'RUNNING' | 'SUCCESS' | 'FAILED' | 'PARTIAL';
  total_count: number;
  success_count: number;
  fail_count: number;
  retry_count: number;
  started_at: string;
  finished_at: string | null;
}

export interface BatchRunResult {
  public_id: string;
  job_type: string;
  biz_date: string;
  status: string;
  total_count: number;
  success_count: number;
  fail_count: number;
  skipped_count: number;
  retry_count: number;
}

export interface BatchJobLogItem {
  object_type: string;
  object_id: string;
  result: 'SUCCESS' | 'FAILED' | 'SKIPPED';
  message: string;
  created_at: string;
}

// ---------------------------------------------------------------------
// CP3 理财与基金（接口清单 §3.7 / §3.8 / §6.9）
// ---------------------------------------------------------------------

export interface WealthProductItem {
  public_id: string;
  product_name: string;
  risk_level: string;
  term_days: number;
  annual_yield: Decimal;
  min_amount: Decimal;
  early_redeem_enabled: boolean;
}

export interface AdminWealthProductItem extends WealthProductItem {
  status: string;
}

export interface WealthBuyResult {
  public_id: string;
  order_no: string;
  txn_no: string;
  product_name: string;
  amount: Decimal;
  annual_yield: Decimal;
  term_days: number;
  start_date: string;
  maturity_date: string;
  status: string;
  balance_after: Decimal;
  txn_time: string;
}

export interface WealthPositionItem {
  order_public_id: string;
  order_no: string;
  product_name: string;
  risk_level: string;
  principal: Decimal;
  annual_yield: Decimal;
  start_date: string;
  maturity_date: string;
  status: string;
  floating_income: Decimal;
  actual_income: Decimal | null;
}

export interface WealthRedeemResult {
  public_id: string;
  order_no: string;
  txn_no: string;
  principal: Decimal;
  income: Decimal;
  amount: Decimal;
  days: number;
  status: string;
  balance_after: Decimal;
  txn_time: string;
}

export interface WealthIncomeItem {
  order_public_id: string;
  order_no: string;
  product_name: string;
  accrual_date: string;
  amount: Decimal;
  status: string;
  paid_at: string | null;
}

export interface FundItem {
  fund_code: string;
  fund_name: string;
  fund_type: string;
  risk_level: string;
  latest_nav: Decimal | null;
  nav_date: string | null;
}

export interface AdminFundItem extends FundItem {
  status: string;
}

export interface FundNavItem {
  nav_date: string;
  unit_nav: Decimal;
}

export interface FundOrderResult {
  public_id: string;
  order_no: string;
  fund_code: string;
  fund_name: string;
  direction: 'SUBSCRIBE' | 'REDEEM';
  nav_snapshot: Decimal;
  nav_date: string;
  amount: Decimal;
  units: Decimal;
  rounding_diff?: Decimal;
  realized_income?: Decimal;
  status: string;
  balance_after: Decimal;
  txn_no: string;
  txn_time: string;
}

export interface FundPositionItem {
  fund_code: string;
  fund_name: string;
  units: Decimal;
  avg_cost: Decimal;
  status: string;
  latest_nav: Decimal | null;
  nav_date: string | null;
  market_value: Decimal | null;
  floating_income: Decimal | null;
}

export interface FundOrderItem {
  public_id: string;
  order_no: string;
  fund_code: string;
  fund_name: string;
  direction: 'SUBSCRIBE' | 'REDEEM';
  amount: Decimal | null;
  units: Decimal | null;
  nav_snapshot: Decimal;
  rounding_diff: Decimal | null;
  realized_income: Decimal | null;
  status: string;
  created_at: string;
}

// ---------------------------------------------------------------------
// CP4 信用卡（接口清单 §3.9 / §6.10）
// ---------------------------------------------------------------------

export interface CardProductItem {
  public_id: string;
  product_name: string;
  card_level: string;
  credit_limit_min: Decimal;
  credit_limit_max: Decimal;
  annual_fee_rule: string;
}

export interface AdminCardProductItem extends CardProductItem {
  status: string;
}

export interface CreditCardItem {
  public_id: string;
  card_no: string; // 脱敏
  product_name: string;
  card_level: string;
  total_limit: Decimal;
  used_limit: Decimal;
  available_limit: Decimal;
  bill_day: number;
  due_day: number;
  status: string;
  issued_at: string;
}

export interface CreditCardApplicationItem {
  public_id: string;
  application_no: string;
  product_name: string;
  status: string;
  approved_limit: Decimal | null;
  reject_reason: string;
  applied_at: string;
}

export interface CreditCardBillItem {
  public_id: string;
  bill_no: string;
  bill_period: string;
  card_public_id: string;
  card_no_masked: string;
  period_start: string;
  period_end: string;
  bill_amount: Decimal;
  paid_amount: Decimal;
  unpaid_amount: Decimal;
  due_date: string;
  status: string;
  generated_at: string;
}

export interface BillItemRow {
  merchant_name: string;
  amount: Decimal;
  posted_at: string;
  txn_no: string;
}

export interface RepayResult {
  txn_no: string;
  bill_id: string;
  amount: Decimal;
  bill_status: string;
  unpaid_amount: Decimal;
  available_limit: Decimal;
  balance_after: Decimal;
  txn_time: string;
}

// ---------------------------------------------------------------------
// CP5 基础统计（接口清单 §3.12 / §6.11）
// ---------------------------------------------------------------------

export interface TxnTrendPoint {
  date: string;
  income: Decimal;
  expense: Decimal;
  count: number;
}

export interface TxnTypeAgg {
  txn_type: string;
  count: number;
  total: Decimal;
}

export interface MerchantAgg {
  merchant_name: string;
  count: number;
  total: Decimal;
}

export interface TransactionStats {
  start_date: string;
  end_date: string;
  total_count: number;
  trend: TxnTrendPoint[];
  by_type: TxnTypeAgg[];
  by_merchant: MerchantAgg[];
}

export interface InvestmentStats {
  deposit: { realized: Decimal; record_count: number };
  wealth: { realized: Decimal; floating: Decimal; holding_principal: Decimal };
  fund: { realized: Decimal; floating: Decimal; market_value: Decimal };
}

export interface CreditCardStats {
  monthly: { month: string; txn_type: string; count: number; total: Decimal }[];
  bills_by_status: { status: string; count: number; billed: Decimal; unpaid: Decimal }[];
  total_limit: Decimal;
  used_limit: Decimal;
}

export interface AdminStats {
  users_total: number;
  users_active: number;
  accounts_total: number;
  accounts_active: number;
  txn_total: number;
  txn_today: number;
  txn_today_amount: Decimal;
  pending_approvals: number;
  credit_cards_total: number;
  credit_cards_active: number;
  deposit_active_count: number;
  deposit_active_principal: Decimal;
  by_type: TxnTypeAgg[];
  daily_trend: { date: string; count: number; total: Decimal }[];
}
// ---------------------------------------------------------------------
// CP6 外汇兑换（接口清单 §3.10 / §6.12）
// ---------------------------------------------------------------------

export interface FxRateItem {
  currency_code: string;
  currency_cn_name: string;
  spot_buy: Decimal | null;
  spot_sell: Decimal | null;
  boc_conversion: Decimal | null;
  norm_spot_buy: Decimal | null;
  norm_spot_sell: Decimal | null;
}

export interface FxRatesResult {
  batch: {
    source_type: string;
    published_at: string;
    quote_unit: number;
    source_name: string;
  } | null;
  expired: boolean;
  list: FxRateItem[];
}

export interface FxQuoteResult {
  quote_id: string;
  direction: 'BUY_FOREX' | 'SELL_FOREX';
  from_currency: string;
  to_currency: string;
  from_amount: Decimal;
  to_amount_estimated: Decimal;
  rate: Decimal;
  rate_type: 'SPOT_SELL' | 'SPOT_BUY';
  fee: Decimal;
  expires_in: number;
  batch_source: string;
  batch_published_at: string;
}

export interface FxOrderResult {
  public_id: string;
  order_no: string;
  txn_no: string;
  direction: string;
  from_currency: string;
  to_currency: string;
  from_amount: Decimal;
  to_amount: Decimal;
  rate_snapshot: Decimal;
  rounding_diff: Decimal;
  cny_equivalent: Decimal;
  fee: Decimal;
  status: string;
  balance_after: Decimal;
  to_balance_after: Decimal;
  txn_time: string;
}

export interface FxOrderItem {
  public_id: string;
  order_no: string;
  direction: string;
  from_currency: string;
  to_currency: string;
  from_amount: Decimal;
  to_amount: Decimal;
  rate_snapshot: Decimal;
  rounding_diff: Decimal;
  cny_equivalent: Decimal;
  status: string;
  created_at: string;
}

export interface AdminFxBatchItem {
  batch_id: string;
  source_type: string;
  status: string;
  need_confirm: boolean;
  quote_unit: number;
  published_at: string;
  collected_at: string;
  remark: string;
}

export interface MarketSourceItem {
  source_id: string;
  source_name: string;
  source_type: string;
  url: string;
  status: string;
  updated_at: string;
}

// ---------------------------------------------------------------------
// CP7 加密货币（接口清单 §3.11 / §6.13）
// ---------------------------------------------------------------------

export interface CryptoPriceItem {
  asset_code: string;
  asset_name: string;
  display_decimals: number;
  usd_price: Decimal;
  quote_currency: string;
  usd_cny_rate: Decimal | null;
  cny_reference_price: Decimal | null;
  source: string;
  collected_at: string;
  expired: boolean;
  /** CP11：较上一条价格快照的涨跌幅（%），无前价 null */
  prev_usd_price: Decimal | null;
  change_pct: Decimal | null;
}

/** CP11：交易链字典（资产-链映射） */
export interface CryptoNetworkItem {
  asset_code: string;
  asset_name: string;
  network_code: string;
  network_name: string;
  address_format: string;
  explorer_url_template: string | null;
}

/** CP11：K线 OHLC（UTC 桶；Windows 侧 OKX 采集写入） */
export interface KlineItem {
  bucket_ts: string;
  open: Decimal;
  high: Decimal;
  low: Decimal;
  close: Decimal;
  volume: Decimal | null;
  source: string;
}

export interface KlineResult {
  asset_code: string;
  interval_minutes: number;
  quote_currency: string;
  list: KlineItem[];
}

/** CP11：用户自有钱包（地址仅审核通过时变更） */
export interface UserWalletItem {
  public_id: string;
  asset_code: string;
  asset_name: string;
  network: string;
  network_name: string;
  address: string;
  label: string | null;
  status: string;
  explorer_url_template: string | null;
  updated_at: string;
  pending: {
    application_public_id: string;
    change_type: 'ADD' | 'MODIFY';
    new_address: string;
    applied_at: string;
  } | null;
}

/** CP11：钱包添加/修改申请记录 */
export interface UserWalletChangeItem {
  public_id: string;
  application_no: string;
  change_type: 'ADD' | 'MODIFY';
  asset_code: string;
  network: string;
  old_address: string | null;
  new_address: string;
  status: 'PENDING' | 'APPROVED' | 'REJECTED';
  reject_reason: string | null;
  applied_at: string;
  reviewed_at: string | null;
}

export interface WalletApplyResult {
  application_public_id: string;
  application_no: string;
  status: string;
}

/** CP11 管理端：链字典维护行 */
export interface AdminNetworkItem {
  network_id: string;
  asset_code: string;
  asset_name: string;
  network_code: string;
  network_name: string;
  address_format: string;
  explorer_url_template: string | null;
  sort_order: number;
  status: string;
}

export interface CryptoOrderResult {
  public_id: string;
  order_no: string;
  asset_code: string;
  network: string;
  direction: 'BUY' | 'SELL';
  price_snapshot: Decimal;
  usd_price: Decimal;
  usd_cny_rate: Decimal | null;
  quantity: Decimal;
  cny_amount: Decimal;
  realized_income?: Decimal;
  status: string;
  balance_after: Decimal;
  txn_no: string;
  txn_time: string;
}

export interface CryptoPositionItem {
  asset_code: string;
  asset_name: string;
  quantity: Decimal;
  avg_cost: Decimal;
  realized_income: Decimal;
  status: string;
  latest_price: Decimal | null;
  market_value: Decimal | null;
  floating_income: Decimal | null;
}

export interface CryptoOrderItem {
  public_id: string;
  order_no: string;
  asset_code: string;
  network: string;
  direction: 'BUY' | 'SELL';
  quantity: Decimal;
  price_snapshot: Decimal;
  usd_price: Decimal | null;
  usd_cny_rate: Decimal | null;
  cny_amount: Decimal;
  realized_income: Decimal | null;
  status: string;
  created_at: string;
}

export interface DemoWalletItem {
  asset_code: string;
  asset_name: string;
  network: string;
  address: string;
  label: string;
  explorer_url_template: string;
}

export interface AdminCryptoAssetItem {
  asset_code: string;
  asset_name: string;
  display_decimals: number;
  is_active: boolean;
  latest_usd: Decimal | null;
  latest_cny: Decimal | null;
  collected_at: string | null;
}

export interface AdminWalletItem {
  address_id: string;
  asset_code: string;
  network: string;
  address: string;
  label: string;
  explorer_url_template: string;
  status: string;
}

// ---------------------------------------------------------------------
// CP8 扩展统计 + 系统参数（接口清单 §3.12 / §3.13 / §6.14）
// ---------------------------------------------------------------------

export interface AssetStats {
  cny_balance: Decimal;
  forex_cny_value: Decimal;
  forex_accounts: {
    currency_code: string;
    balance: Decimal;
    rate: Decimal | null;
    cny_value: Decimal | null;
  }[];
  forex_rate_time: string | null;
  deposit_principal: Decimal;
  wealth_principal: Decimal;
  fund_market_value: Decimal;
  crypto_market_value: Decimal;
  total_cny_equivalent: Decimal;
}

export interface FxStats {
  by_currency_pair: {
    from_currency: string;
    to_currency: string;
    count: number;
    cny_total: Decimal;
  }[];
  monthly: { month: string; count: number; cny_total: Decimal }[];
}

export interface CryptoStats {
  by_asset: { asset_code: string; direction: string; count: number; cny_total: Decimal }[];
  realized_total: Decimal;
  floating_total: Decimal;
}

export interface SystemConfigItem {
  config_key: string;
  config_value: string;
  value_type: string;
  value_range: string;
  description: string;
  updated_at: string;
}