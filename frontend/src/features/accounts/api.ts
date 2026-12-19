import { api } from '@/services/http';
import type {
  AccountApplicationItem,
  AccountDetail,
  AccountItem,
  PageQuery,
  PageResult,
} from '@/types/api';

/**
 * 账户接口（接口清单 §3.3）。B3 只读列表；B5 开户申请/详情/默认别名/销户申请。
 * 金额字段全部 Decimal 字符串；可用余额由后端 SQL 计算。
 */
export const accountsApi = {
  list: (params: PageQuery) => api.get<PageResult<AccountItem>>('/v1/accounts', params),

  applyOpen: (currencyCode: string) =>
    api.post<{ public_id: string; application_no: string; status: string }>(
      '/v1/account-applications',
      { currency_code: currencyCode },
    ),

  listApplications: (params: PageQuery & { status?: string }) =>
    api.get<PageResult<AccountApplicationItem>>('/v1/account-applications', params),

  detail: (publicId: string) => api.get<AccountDetail>(`/v1/accounts/${publicId}`),

  setDefaultAlias: (publicId: string, body: { account_alias?: string; is_default?: boolean }) =>
    api.put<{ updated: boolean }>(`/v1/accounts/${publicId}/default`, body),

  applyClose: (publicId: string, reason: string) =>
    api.post<{ status: string }>(`/v1/accounts/${publicId}/close`, { reason }),
};

/** 借记卡接口（接口清单 §3.3，B5） */
export const cardsApi = {
  list: () => api.get<{ list: import('@/types/api').CardItem[] }>('/v1/cards'),

  /** 验证交易密码后查看完整卡号与关联账号 */
  reveal: (publicId: string, tradePassword: string) =>
    api.post<{ card_no: string; account_no: string; currency_code: string }>(
      `/v1/cards/${publicId}/reveal`,
      { trade_password: tradePassword },
    ),

  /** 挂失即时生效（账户+卡联动 LOST） */
  loss: (publicId: string) => api.post<{ status: string }>(`/v1/cards/${publicId}/loss`),

  /** 解挂申请（走审核） */
  unloss: (publicId: string, reason?: string) =>
    api.post<{ status: string }>(`/v1/cards/${publicId}/unloss`, { reason: reason ?? '' }),
};