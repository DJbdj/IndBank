import { api } from '@/services/http';
import type {
  AdminCardProductItem,
  BillItemRow,
  CardProductItem,
  CreditCardApplicationItem,
  CreditCardBillItem,
  CreditCardItem,
  PageQuery,
  PageResult,
  RepayResult,
  TransactionItem,
} from '@/types/api';

/**
 * 信用卡闭环接口（接口清单 §3.9，CP4/C3）。
 * 还款为资金写接口：idempotent: true。
 * 出账走管理端批处理 CREDIT_BILL（sp_generate_credit_card_bill）。
 */
export const creditCardsApi = {
  products: () => api.get<{ list: CardProductItem[] }>('/v1/card-products'),

  apply: (body: { card_product_id: string; occupation: string; annual_income: string }) =>
    api.post<{ public_id: string; application_no: string; status: string }>(
      '/v1/credit-card-applications',
      body,
    ),

  myCards: () =>
    api.get<{ cards: CreditCardItem[]; applications: CreditCardApplicationItem[] }>(
      '/v1/credit-cards',
    ),

  bills: (params: PageQuery & { status?: string; card_id?: string }) =>
    api.get<PageResult<CreditCardBillItem>>('/v1/credit-card-bills', params),

  billItems: (billPublicId: string, params: PageQuery) =>
    api.get<PageResult<BillItemRow>>(`/v1/credit-card-bills/${billPublicId}/items`, params),

  repay: (body: {
    bill_id: string;
    account_id: string;
    amount: string;
    trade_password: string;
  }) => api.post<RepayResult>('/v1/credit-card-payments', body, { idempotent: true }),

  transactions: (params: PageQuery & { txn_type?: string }) =>
    api.get<PageResult<TransactionItem & { biz_order_no: string }>>(
      '/v1/credit-card-transactions',
      params,
    ),
};

/** 管理端：卡产品（接口清单 §3.13） */
export const adminCardProductsApi = {
  list: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<AdminCardProductItem>>('/v1/admin/card-products', params),

  create: (body: {
    product_name: string;
    card_level: string;
    credit_limit_min: string;
    credit_limit_max: string;
    annual_fee_rule: string;
  }) => api.post<{ public_id: string; status: string }>('/v1/admin/card-products', body),

  update: (
    publicId: string,
    body: { product_name?: string; annual_fee_rule?: string; status?: 'ACTIVE' | 'DISABLED' },
  ) => api.put<{ public_id: string; status: string }>(`/v1/admin/card-products/${publicId}`, body),
};