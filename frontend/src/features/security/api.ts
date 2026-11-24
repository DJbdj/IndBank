import { api } from '@/services/http';
import type { LoginLogItem, PageQuery, PageResult } from '@/types/api';

/** 安全中心接口（接口清单 §3.1；B3 实现本人登录记录，会话管理 B4） */
export const securityApi = {
  loginLogs: (params: PageQuery & { result?: 'SUCCESS' | 'FAILED' }) =>
    api.get<PageResult<LoginLogItem>>('/v1/security/login-logs', params),
};