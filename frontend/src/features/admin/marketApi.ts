import { api } from '@/services/http';
import type {
  AdminCryptoAssetItem,
  AdminFxBatchItem,
  AdminWalletItem,
  MarketSourceItem,
  PageQuery,
  PageResult,
  SystemConfigItem,
} from '@/types/api';

/** 管理端：外汇行情 / 加密资产 / 数据源 / 系统参数（接口清单 §3.13，CP6–8） */
export const adminMarketApi = {
  fxBatches: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<AdminFxBatchItem>>('/v1/admin/fx/rates', params),

  publishFxManual: (body: {
    items: { currency_code: string; spot_buy: string; spot_sell: string; boc_conversion: string }[];
    remark?: string;
  }) => api.post<{ batch_id: string; status: string }>('/v1/admin/fx/rates', body),

  confirmFxBatch: (batchId: string) =>
    api.post<{ batch_id: string; status: string }>(`/v1/admin/fx/rates/${batchId}/confirm`),

  collectFx: () =>
    api.post<{
      collected: boolean;
      batch_id: string;
      /** collected / need_confirm / duplicate / fetch_failed / parse_empty / db_error */
      reason: string;
      reason_text: string;
      /** 源端最新批次发布时间（duplicate 时非空，用于判断中行是否发了新批） */
      source_published_at: string;
    }>('/v1/admin/fx/collect'),

  sources: () => api.get<{ list: MarketSourceItem[] }>('/v1/admin/market-sources'),

  updateSource: (sourceId: string, status: 'ACTIVE' | 'DISABLED') =>
    api.put<{ source_id: string; status: string }>(`/v1/admin/market-sources/${sourceId}`, { status }),

  cryptoAssets: () => api.get<{ list: AdminCryptoAssetItem[] }>('/v1/admin/crypto/assets'),

  updateCryptoAsset: (assetCode: string, isActive: boolean) =>
    api.put<{ asset_code: string; is_active: boolean }>(`/v1/admin/crypto/assets/${assetCode}`, {
      is_active: isActive,
    }),

  publishCryptoPrice: (body: { asset_code: string; usd_price: string }) =>
    api.post<{ asset_code: string; usd_price: string; usd_cny_rate: string; cny_reference_price: string }>(
      '/v1/admin/crypto/prices',
      body,
    ),

  wallets: () => api.get<{ list: AdminWalletItem[] }>('/v1/admin/wallets'),

  createWallet: (body: {
    asset_code: string;
    network: string;
    address: string;
    label?: string;
    explorer_url_template?: string;
  }) => api.post<{ address_id: string; status: string }>('/v1/admin/wallets', body),

  updateWallet: (addressId: string, body: { label?: string; status?: 'ACTIVE' | 'DISABLED' }) =>
    api.put<{ address_id: string }>(`/v1/admin/wallets/${addressId}`, body),

  systemConfig: () => api.get<{ list: SystemConfigItem[] }>('/v1/admin/system-config'),

  updateConfig: (key: string, value: string) =>
    api.put<{ config_key: string; config_value: string }>(`/v1/admin/system-config/${key}`, {
      config_value: value,
    }),
};