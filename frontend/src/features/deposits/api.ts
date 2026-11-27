import { api } from '@/services/http';
import type {
  AdminDepositProductItem,
  DepositContractItem,
  DepositOpenResult,
  DepositProductItem,
  DepositWithdrawResult,
  InterestRecordItem,
  PageQuery,
  PageResult,
} from '@/types/api';

/**
 * 存款业务接口（接口清单 §3.6，CP2/C1）。
 * 存入/支取为资金写接口：idempotent: true。
 * 计息口径：单利 算头不算尾 实际天数/365（BR-DEP-02），全部后端 SQL 计算。
 */
export const depositsApi = {
  products: () => api.get<{ list: DepositProductItem[] }>('/v1/deposit-products'),

  open: (body: {
    product_id: string;
    account_id: string;
    amount: string;
    trade_password: string;
  }) => api.post<DepositOpenResult>('/v1/deposits', body, { idempotent: true }),

  list: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<DepositContractItem>>('/v1/deposits', params),

  earlyWithdraw: (publicId: string, tradePassword: string) =>
    api.post<DepositWithdrawResult>(
      `/v1/deposits/${publicId}/early-withdraw`,
      { trade_password: tradePassword },
      { idempotent: true },
    ),

  withdraw: (publicId: string, tradePassword: string) =>
    api.post<DepositWithdrawResult>(
      `/v1/deposits/${publicId}/withdraw`,
      { trade_password: tradePassword },
      { idempotent: true },
    ),

  interest: (publicId: string) =>
    api.get<{ list: InterestRecordItem[] }>(`/v1/deposits/${publicId}/interest`),
};

/** 管理端：存款产品（接口清单 §3.13） */
export const adminDepositsApi = {
  products: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<AdminDepositProductItem>>('/v1/admin/deposit-products', params),

  createProduct: (body: {
    product_name: string;
    term_months: number;
    annual_rate: string;
    min_amount?: string;
  }) => api.post<{ public_id: string; status: string }>('/v1/admin/deposit-products', body),

  updateProduct: (
    publicId: string,
    body: {
      product_name?: string;
      annual_rate?: string;
      min_amount?: string;
      status?: 'ACTIVE' | 'DISABLED';
    },
  ) => api.put<{ public_id: string; status: string }>(`/v1/admin/deposit-products/${publicId}`, body),
};