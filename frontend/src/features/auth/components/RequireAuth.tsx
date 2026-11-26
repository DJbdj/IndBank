import { useEffect } from 'react';
import type { ReactNode } from 'react';
import { Navigate, useLocation } from 'react-router-dom';
import { Spin } from 'antd';
import { useAuthStore } from '@/features/auth/store';
import type { Endpoint } from '@/types/api';

/**
 * 路由守卫（B3）。⚠️ 只是 UX，不是权限控制（AGENTS §6）：
 * 隐藏路由/菜单不能替代后端校验，越权测试以后端 40301 为准。
 * 刷新后通过 GET /profile 恢复会话（Cookie 仍在则无感续期）。
 */
export default function RequireAuth({
  endpoint,
  children,
}: {
  endpoint: Endpoint;
  children: ReactNode;
}) {
  const user = useAuthStore((s) => s.user);
  const ready = useAuthStore((s) => s.ready);
  const restore = useAuthStore((s) => s.restore);
  const { pathname } = useLocation();

  useEffect(() => {
    void restore();
  }, [restore]);

  if (!ready) return <Spin fullscreen description="正在验证登录状态…" />;
  if (!user) return <Navigate to={endpoint === 'ADMIN' ? '/admin/login' : '/login'} replace />;
  // 首登/重置强制改密：除改密页外一律跳转（后端 AuthFilter 同样拦截）
  if (user.must_change_password && pathname !== '/portal/password' && pathname !== '/admin/password') {
    return <Navigate to={endpoint === 'ADMIN' ? '/admin/password' : '/portal/password'} replace />;
  }
  // 端别不符：管理员不办理个人业务，普通用户不进管理端（角色边界 2.3）
  if (user.role !== endpoint) {
    return <Navigate to={user.role === 'ADMIN' ? '/admin/dashboard' : '/portal/health'} replace />;
  }
  return <>{children}</>;
}