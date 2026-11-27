import { api } from '@/services/http';
import type {
  AdminLimitConfigItem,
  AdminMerchantItem,
  DemoDepositResult,
  LimitItem,
  LimitUsageItem,
  MerchantItem,
  PageQuery,
  PageResult,
  PaymentResult,
} from '@/types/api';

/**
 * 资金引擎 Part2 接口（接口清单 §3.3/§3.4/§3.5，CP1）。
 * 消费/模拟入金为资金写接口：idempotent: true（AGENTS §6）。
 * 金额一律 Decimal 字符串；运算在后端 SQL DECIMAL 内完成。
 */
export const paymentsApi = {
  simulatedDeposit: (accountId: string, body: { amount: string; remark?: string }) =>
    api.post<DemoDepositResult>(`/v1/accounts/${accountId}/simulated-deposit`, body, {
      idempotent: true,
    }),

  pay: (body: {
    channel: 'DEBIT' | 'CREDIT';
    source_id: string;
    merchant_id: string;
    amount: string;
    trade_password: string;
    remark?: string;
  }) => api.post<PaymentResult>('/v1/payments', body, { idempotent: true }),

  merchants: (params: PageQuery & { category?: string }) =>
    api.get<PageResult<MerchantItem>>('/v1/merchants', params),

  limits: () => api.get<{ list: LimitItem[] }>('/v1/limits'),

  updateLimit: (body: {
    txn_type: string;
    per_txn_limit: string;
    daily_limit: string;
    trade_password: string;
  }) => api.put<{ txn_type: string; per_txn_limit: string; daily_limit: string }>('/v1/limits', body),

  usage: () => api.get<{ date: string; list: LimitUsageItem[] }>('/v1/limits/usage'),
};

/** 管理端：商户 / 限额配置（接口清单 §3.13） */
export const adminPaymentsApi = {
  merchants: (params: PageQuery & { keyword?: string; status?: string }) =>
    api.get<PageResult<AdminMerchantItem>>('/v1/admin/merchants', params),

  createMerchant: (body: { merchant_name: string; category: string }) =>
    api.post<{ public_id: string; status: string }>('/v1/admin/merchants', body),

  updateMerchant: (
    publicId: string,
    body: { merchant_name?: string; category?: string; status?: 'ACTIVE' | 'DISABLED' },
  ) => api.put<{ public_id: string; status: string }>(`/v1/admin/merchants/${publicId}`, body),

  limits: () => api.get<{ list: AdminLimitConfigItem[] }>('/v1/admin/limits'),

  updateLimitConfig: (
    txnType: string,
    body: {
      per_txn_default?: string;
      per_txn_max?: string;
      daily_default?: string;
      daily_max?: string;
      is_enabled?: boolean;
    },
  ) => api.put<{ txn_type: string }>(`/v1/admin/limits/${txnType}`, body),
};