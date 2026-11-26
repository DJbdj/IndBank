import { api } from '@/services/http';
import type { LoginLogItem, PageQuery, PageResult, PrivacyConsent, SessionItem } from '@/types/api';

/** 安全中心接口（接口清单 §3.1/§3.2；B3 登录记录 + B4 会话/隐私） */
export const securityApi = {
  loginLogs: (params: PageQuery & { result?: 'SUCCESS' | 'FAILED' }) =>
    api.get<PageResult<LoginLogItem>>('/v1/security/login-logs', params),

  sessions: () => api.get<{ list: SessionItem[]; max_concurrent: number }>('/v1/security/sessions'),

  revokeSession: (publicId: string) =>
    api.del<{ revoked: boolean }>(`/v1/security/sessions/${publicId}`),

  privacy: () => api.get<PrivacyConsent>('/v1/privacy/consent'),

  consent: (policyVersion: string) =>
    api.post<{ consented: boolean; policy_version: string }>('/v1/privacy/consent', {
      policy_version: policyVersion,
    }),
};