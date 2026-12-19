import { create } from 'zustand';
import { authApi } from '@/features/auth/api';
import { setUnauthorizedHandler } from '@/services/http';
import type { Endpoint, LoginResponse, SessionUser } from '@/types/api';

/**
 * 登录态（B3）。⚠️ 这只是 UX 状态，不是权限控制：
 * 后端每个接口都独立校验会话 + 角色 + 数据归属（AGENTS §6）。
 * 令牌在 HttpOnly Cookie，store 只存脱敏用户信息。
 */
interface AuthState {
  user: SessionUser | null;
  /** restore() 是否已完成（路由守卫据此决定等待/放行/跳转） */
  ready: boolean;
  login: (username: string, password: string, endpoint: Endpoint) => Promise<LoginResponse>;
  verifyLogin: (challengeId: string, smsCode: string, endpoint: Endpoint) => Promise<SessionUser>;
  logout: () => Promise<void>;
  restore: () => Promise<void>;
  clear: () => void;
}

export const useAuthStore = create<AuthState>((set, get) => ({
  user: null,
  ready: false,

  login: async (username, password, endpoint) => {
    const res = await authApi.login(username, password, endpoint);
    if ('challenge_required' in res) {
      return res;
    }
    set({ user: res.user, ready: true });
    return res;
  },

  verifyLogin: async (challengeId, smsCode, endpoint) => {
    const res = await authApi.verifyLogin(challengeId, smsCode, endpoint);
    set({ user: res.user, ready: true });
    return res.user;
  },

  logout: async () => {
    try {
      await authApi.logout();
    } finally {
      get().clear();
    }
  },

  restore: async () => {
    if (get().ready) return;
    try {
      const p = await authApi.profile();
      set({
        user: {
          public_id: p.public_id,
          username: p.username,
          real_name: p.real_name,
          phone: p.phone,
          must_change_password: p.must_change_password,
          role: p.role,
        },
        ready: true,
      });
    } catch {
      set({ user: null, ready: true });
    }
  },

  clear: () => set({ user: null, ready: true }),
}));

// 401 全局处理：清登录态并按当前端别跳对应登录页（双端隔离 DF-27）
setUnauthorizedHandler(() => {
  useAuthStore.getState().clear();
  const target = window.location.pathname.startsWith('/admin') ? '/admin/login' : '/login';
  window.location.assign(target);
});