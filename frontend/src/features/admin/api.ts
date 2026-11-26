import { api } from '@/services/http';
import type {
  AdminUserItem,
  AuditLogItem,
  LoginLogItem,
  PageQuery,
  PageResult,
} from '@/types/api';

/** 管理端 B4 接口（接口清单 §3.13；角色+归属由后端 AdminFilter 校验） */
export const adminApi = {
  users: (params: PageQuery & { keyword?: string; status?: string }) =>
    api.get<PageResult<AdminUserItem>>('/v1/admin/users', params),

  userStatus: (publicId: string, status: 'ACTIVE' | 'DISABLED') =>
    api.put<{ status: string }>(`/v1/admin/users/${publicId}/status`, { status }),

  /** P1：一次性临时密码，仅本次响应展示，线下告知 */
  resetPassword: (publicId: string) =>
    api.post<{ temporary_password: string; must_change_password: boolean }>(
      `/v1/admin/users/${publicId}/reset-password`,
    ),

  loginLogs: (params: PageQuery & { keyword?: string; result?: string; login_type?: string }) =>
    api.get<PageResult<LoginLogItem>>('/v1/admin/login-logs', params),

  auditLogs: (params: PageQuery & { keyword?: string; action_type?: string; result?: string }) =>
    api.get<PageResult<AuditLogItem>>('/v1/admin/audit-logs', params),
};