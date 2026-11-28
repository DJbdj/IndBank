import { api } from '@/services/http';
import type {
  CryptoOrderItem,
  CryptoOrderResult,
  CryptoPositionItem,
  CryptoPriceItem,
  DemoWalletItem,
  PageQuery,
  PageResult,
} from '@/types/api';

/**
 * 加密货币接口（接口清单 §3.11，CP7/C5）。
 * 模拟买卖为资金写接口：idempotent: true。
 * 真实行情 / 模拟交易 / 公开地址展示；不涉及私钥与链上转账（BR-CR-05）。
 */
export const cryptoApi = {
  prices: () => api.get<{ list: CryptoPriceItem[]; ttl_minutes: number }>('/v1/crypto/prices'),

  order: (body: {
    asset_code: string;
    account_id: string;
    direction: 'BUY' | 'SELL';
    amount?: string;
    quantity?: string;
    trade_password: string;
  }) => api.post<CryptoOrderResult>('/v1/crypto/orders', body, { idempotent: true }),

  positions: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<CryptoPositionItem>>('/v1/crypto/positions', params),

  orders: (params: PageQuery & { direction?: string }) =>
    api.get<PageResult<CryptoOrderItem>>('/v1/crypto/orders', params),

  wallets: () =>
    api.get<{ list: DemoWalletItem[]; disclaimer: string }>('/v1/crypto/wallets'),
};