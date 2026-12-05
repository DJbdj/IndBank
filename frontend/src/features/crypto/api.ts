import { api } from '@/services/http';
import type {
  CryptoNetworkItem,
  CryptoOrderItem,
  CryptoOrderResult,
  CryptoPositionItem,
  CryptoPriceItem,
  DemoWalletItem,
  KlineResult,
  PageQuery,
  PageResult,
  UserWalletChangeItem,
  UserWalletItem,
  WalletApplyResult,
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
    network: string;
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

  // ---- CP11：链字典 / K线 / 用户钱包 ----
  networks: (assetCode?: string) =>
    api.get<{ list: CryptoNetworkItem[] }>('/v1/crypto/networks', assetCode ? { asset_code: assetCode } : {}),

  klines: (params: { asset: string; interval?: number; limit?: number }) =>
    api.get<KlineResult>('/v1/crypto/klines', params),

  myWallets: () => api.get<{ list: UserWalletItem[] }>('/v1/crypto/my-wallets'),

  addWallet: (body: { asset_code: string; network: string; address: string; label?: string }) =>
    api.post<WalletApplyResult>('/v1/crypto/my-wallets', body),

  changeWallet: (walletPublicId: string, body: { new_address: string; label?: string }) =>
    api.put<WalletApplyResult>(`/v1/crypto/my-wallets/${walletPublicId}`, body),

  myWalletApplications: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<UserWalletChangeItem>>('/v1/crypto/my-wallet-applications', params),
};