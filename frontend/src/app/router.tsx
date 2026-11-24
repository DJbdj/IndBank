import { createBrowserRouter, Navigate } from 'react-router-dom';
import UserLayout from '@/layouts/UserLayout';
import AdminLayout from '@/layouts/AdminLayout';
import HealthPage from '@/features/health/pages/HealthPage';
import LoginPage from '@/features/auth/pages/LoginPage';
import RequireAuth from '@/features/auth/components/RequireAuth';
import AccountListPage from '@/features/accounts/pages/AccountListPage';
import LoginLogsPage from '@/features/security/pages/LoginLogsPage';
import PlaceholderPage from '@/components/PlaceholderPage';

/**
 * 路由表。用户端 /portal/*，管理端 /admin/*，两套 Layout 分离。
 *
 * B3 已接入路由守卫（RequireAuth）：刷新后以 GET /profile 恢复会话。
 * 注意组件验收表第 7 项：前端路由守卫只管菜单和路由展示，
 * 后端必须同时验证"角色权限"和"数据归属"，不能只靠前端隐藏按钮。
 * 验收方式是越权测试——改 ID 访问他人账户/订单/账单。
 *
 * 登录入口双端隔离（DF-27）：/login 与 /admin/login 在守卫之外。
 */
export const router = createBrowserRouter([
  { path: '/', element: <Navigate to="/portal/health" replace /> },
  { path: '/login', element: <LoginPage endpoint="USER" /> },
  { path: '/admin/login', element: <LoginPage endpoint="ADMIN" /> },

  {
    path: '/portal',
    element: (
      <RequireAuth endpoint="USER">
        <UserLayout />
      </RequireAuth>
    ),
    children: [
      { index: true, element: <Navigate to="/portal/health" replace /> },
      { path: 'health', element: <HealthPage /> },
      { path: 'accounts', element: <AccountListPage /> },
      { path: 'security', element: <LoginLogsPage /> },
      { path: 'transactions', element: <PlaceholderPage title="转账与消费" batch="B6" /> },
      { path: 'deposits', element: <PlaceholderPage title="存款业务" batch="C1" /> },
      { path: 'investments', element: <PlaceholderPage title="理财与基金" batch="C2" /> },
      { path: 'credit-cards', element: <PlaceholderPage title="信用卡" batch="C3" /> },
      { path: 'forex', element: <PlaceholderPage title="外汇兑换" batch="C4" /> },
      { path: 'statistics', element: <PlaceholderPage title="统计与查询" batch="B8" /> },
    ],
  },

  {
    path: '/admin',
    element: (
      <RequireAuth endpoint="ADMIN">
        <AdminLayout />
      </RequireAuth>
    ),
    children: [
      { index: true, element: <Navigate to="/admin/dashboard" replace /> },
      { path: 'dashboard', element: <PlaceholderPage title="概览" batch="B8" /> },
      { path: 'users', element: <PlaceholderPage title="用户管理" batch="B4" /> },
      { path: 'reviews', element: <PlaceholderPage title="业务审核" batch="B5" /> },
      { path: 'products', element: <PlaceholderPage title="基础数据维护" batch="B9" /> },
      { path: 'system', element: <PlaceholderPage title="系统管理" batch="B9" /> },
    ],
  },

  { path: '*', element: <PlaceholderPage title="页面不存在" /> },
]);