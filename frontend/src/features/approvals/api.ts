import { api } from '@/services/http';
import type {
  AdminAccountItem,
  ApprovalDetail,
  ApprovalItem,
  PageQuery,
  PageResult,
} from '@/types/api';

/** 审核中心 + 管理端账户（接口清单 §3.13 + B5 登记 /admin/accounts） */
export const approvalsApi = {
  list: (params: PageQuery & { biz_type?: string; result?: string }) =>
    api.get<PageResult<ApprovalItem>>('/v1/admin/approvals', params),

  detail: (publicId: string) => api.get<ApprovalDetail>(`/v1/admin/approvals/${publicId}`),

  /** CREDIT_CARD 通过须带审批额度 approved_limit（5000–50000，卡产品范围内） */
  approve: (publicId: string, reason?: string, approvedLimit?: string) =>
    api.post<{ result: string }>(`/v1/admin/approvals/${publicId}/approve`, {
      reason: reason ?? '',
      ...(approvedLimit ? { approved_limit: approvedLimit } : {}),
    }),

  reject: (publicId: string, reason: string) =>
    api.post<{ result: string }>(`/v1/admin/approvals/${publicId}/reject`, { reason }),
};

export const adminAccountsApi = {
  list: (params: PageQuery & { keyword?: string; status?: string }) =>
    api.get<PageResult<AdminAccountItem>>('/v1/admin/accounts', params),

  freeze: (publicId: string, reason: string) =>
    api.put<{ status: string }>(`/v1/admin/accounts/${publicId}/freeze`, { reason }),

  /** 发起解冻（创建 UNFREEZE 审核，审核通过后恢复） */
  initUnfreeze: (publicId: string, reason: string) =>
    api.put<{ status: string }>(`/v1/admin/accounts/${publicId}/unfreeze`, { reason }),
};