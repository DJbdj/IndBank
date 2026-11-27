import { api } from '@/services/http';
import type {
  AdminFundItem,
  AdminWealthProductItem,
  FundItem,
  FundNavItem,
  FundOrderItem,
  FundOrderResult,
  FundPositionItem,
  PageQuery,
  PageResult,
  WealthBuyResult,
  WealthIncomeItem,
  WealthPositionItem,
  WealthProductItem,
  WealthRedeemResult,
} from '@/types/api';

/**
 * 理财与基金接口（接口清单 §3.7/§3.8，CP3/C2）。
 * 购买/赎回/申购为资金写接口：idempotent: true。
 * 净值/份额/收益一律 Decimal 字符串；运算全部后端 SQL DECIMAL。
 */
export const wealthApi = {
  products: () => api.get<{ list: WealthProductItem[] }>('/v1/wealth-products'),

  buy: (body: {
    product_id: string;
    account_id: string;
    amount: string;
    trade_password: string;
    risk_confirmed?: boolean;
  }) => api.post<WealthBuyResult>('/v1/wealth-orders', body, { idempotent: true }),

  positions: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<WealthPositionItem>>('/v1/wealth-positions', params),

  redeem: (orderPublicId: string, tradePassword: string) =>
    api.post<WealthRedeemResult>(
      `/v1/wealth-orders/${orderPublicId}/redeem`,
      { trade_password: tradePassword },
      { idempotent: true },
    ),

  income: () =>
    api.get<{ list: WealthIncomeItem[]; realized_total: string }>('/v1/wealth-income'),
};

export const fundsApi = {
  list: () => api.get<{ list: FundItem[] }>('/v1/funds'),

  nav: (fundCode: string, days?: number) =>
    api.get<{ fund_code: string; fund_name: string; list: FundNavItem[] }>(
      `/v1/funds/${fundCode}/nav`,
      days ? { days } : undefined,
    ),

  order: (body: {
    fund_code: string;
    account_id: string;
    direction: 'SUBSCRIBE' | 'REDEEM';
    amount?: string;
    units?: string;
    trade_password: string;
  }) => api.post<FundOrderResult>('/v1/fund-orders', body, { idempotent: true }),

  positions: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<FundPositionItem>>('/v1/fund-positions', params),

  orders: (params: PageQuery & { direction?: string }) =>
    api.get<PageResult<FundOrderItem>>('/v1/fund-orders', params),
};

/** 管理端：理财产品 / 基金 / 净值（接口清单 §3.13） */
export const adminInvestApi = {
  wealthProducts: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<AdminWealthProductItem>>('/v1/admin/wealth-products', params),

  createWealthProduct: (body: {
    product_name: string;
    risk_level: string;
    term_days: number;
    annual_yield: string;
    min_amount: string;
  }) => api.post<{ public_id: string; status: string }>('/v1/admin/wealth-products', body),

  updateWealthProduct: (
    publicId: string,
    body: {
      product_name?: string;
      annual_yield?: string;
      min_amount?: string;
      status?: 'ON_SALE' | 'OFF_SALE';
    },
  ) => api.put<{ public_id: string; status: string }>(`/v1/admin/wealth-products/${publicId}`, body),

  funds: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<AdminFundItem>>('/v1/admin/funds', params),

  createFund: (body: {
    fund_code: string;
    fund_name: string;
    fund_type: string;
    risk_level: string;
  }) => api.post<{ fund_code: string; status: string }>('/v1/admin/funds', body),

  updateFund: (fundCode: string, body: { fund_name?: string; status?: 'ACTIVE' | 'DISABLED' }) =>
    api.put<{ fund_code: string; status: string }>(`/v1/admin/funds/${fundCode}`, body),

  publishNav: (
    fundCode: string,
    body: { nav_date: string; unit_nav: string; correction?: boolean },
  ) =>
    api.post<{ fund_code: string; nav_date: string; unit_nav: string; corrected: boolean }>(
      `/v1/admin/funds/${fundCode}/nav`,
      body,
    ),
};