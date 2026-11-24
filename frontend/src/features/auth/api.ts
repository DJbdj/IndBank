import { api } from '@/services/http';
import type { Endpoint, LoginResult, Profile } from '@/types/api';

/**
 * 认证与会话接口（接口清单 §3.1，B3 最小闭环）。
 * 会话令牌在 HttpOnly Cookie 中，前端不可读也不需读；
 * withCredentials 由 services/http.ts 统一开启。
 * B4 扩展：注册 / 改密 / 交易密码 / 会话管理。
 */
export const authApi = {
  login: (username: string, password: string, endpoint: Endpoint = 'USER') =>
    api.post<LoginResult>(
      endpoint === 'ADMIN' ? '/v1/admin/auth/login' : '/v1/auth/login',
      { username, password },
    ),

  logout: () => api.post<{ logged_out: boolean }>('/v1/auth/logout'),

  /** 本人资料（脱敏），兼作刷新后的会话恢复探针 */
  profile: () => api.get<Profile>('/v1/profile'),
};