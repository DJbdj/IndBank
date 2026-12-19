import { api } from '@/services/http';
import type { Endpoint, LoginResponse, LoginResult, ProfileFull, RegisterResult } from '@/types/api';

/**
 * 认证与会话接口（接口清单 §3.1，B3 最小闭环）。
 * 会话令牌在 HttpOnly Cookie 中，前端不可读也不需读；
 * withCredentials 由 services/http.ts 统一开启。
 * B4 扩展：注册 / 改密 / 交易密码 / 会话管理。
 */
export const authApi = {
  login: (username: string, password: string, endpoint: Endpoint = 'USER') =>
    api.post<LoginResponse>(
      endpoint === 'ADMIN' ? '/v1/admin/auth/login' : '/v1/auth/login',
      { username, password },
    ),

  /** 异常登录环境模拟手机验证码二次核验 */
  verifyLogin: (challengeId: string, smsCode: string, endpoint: Endpoint = 'USER') =>
    api.post<LoginResult>(
      endpoint === 'ADMIN' ? '/v1/admin/auth/login/verify' : '/v1/auth/login/verify',
      { challenge_id: challengeId, sms_code: smsCode },
    ),

  logout: () => api.post<{ logged_out: boolean }>('/v1/auth/logout'),

  /** 本人资料（脱敏）+ 安全状态，兼作刷新后的会话恢复探针 */
  profile: () => api.get<ProfileFull>('/v1/profile'),

  /** 注册（FR-AUTH-01；不自动开户/不自动登录） */
  register: (body: {
    username: string;
    password: string;
    real_name: string;
    id_card: string;
    phone: string;
    consent_version: string;
  }) => api.post<RegisterResult>('/v1/auth/register', body),

  /** 修改登录密码（成功后全部会话失效，须重新登录） */
  changePassword: (body: { old_password: string; new_password: string; confirm_password: string }) =>
    api.put<{ relogin: boolean }>('/v1/auth/password', body),

  /** 交易密码设置/修改（首设带 login_password，修改带 old_trade_password） */
  changeTradePassword: (body: {
    new_trade_password: string;
    login_password?: string;
    old_trade_password?: string;
  }) => api.put<{ mode: 'set' | 'changed' }>('/v1/auth/trade-password', body),
};