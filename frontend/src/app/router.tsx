import { createBrowserRouter, Navigate } from 'react-router-dom';
import UserLayout from '@/layouts/UserLayout';
import AdminLayout from '@/layouts/AdminLayout';
import HealthPage from '@/features/health/pages/HealthPage';
import LoginPage from '@/features/auth/pages/LoginPage';
import RegisterPage from '@/features/auth/pages/RegisterPage';
import ForcePasswordPage from '@/features/auth/pages/ForcePasswordPage';
import RequireAuth from '@/features/auth/components/RequireAuth';
import AccountListPage from '@/features/accounts/pages/AccountListPage';
import AccountOpenPage from '@/features/accounts/pages/AccountOpenPage';
import AccountDetailPage from '@/features/accounts/pages/AccountDetailPage';
import MyApplicationsPage from '@/features/accounts/pages/MyApplicationsPage';
import CardsPage from '@/features/cards/pages/CardsPage';
import TransferPage from '@/features/transfers/pages/TransferPage';
import TransactionsPage from '@/features/transfers/pages/TransactionsPage';
import ReviewWorkbenchPage from '@/features/admin/pages/ReviewWorkbenchPage';
import AdminAccountsPage from '@/features/admin/pages/AdminAccountsPage';
import SecurityPage from '@/features/security/pages/SecurityPage';
import ProfilePage from '@/features/profile/pages/ProfilePage';
import AdminUsersPage from '@/features/admin/pages/AdminUsersPage';
import AdminLogsPage from '@/features/admin/pages/AdminLogsPage';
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
  { path: '/register', element: <RegisterPage /> },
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
      { path: 'accounts/:id', element: <AccountDetailPage /> },
      { path: 'account-open', element: <AccountOpenPage /> },
      { path: 'applications', element: <MyApplicationsPage /> },
      { path: 'cards', element: <CardsPage /> },
      { path: 'profile', element: <ProfilePage /> },
      { path: 'security', element: <SecurityPage /> },
      { path: 'password', element: <ForcePasswordPage /> },
      { path: 'transfers', element: <TransferPage /> },
      { path: 'transactions', element: <TransactionsPage /> },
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
      { path: 'users', element: <AdminUsersPage /> },
      { path: 'logs', element: <AdminLogsPage /> },
      { path: 'password', element: <ForcePasswordPage /> },
      { path: 'reviews', element: <ReviewWorkbenchPage /> },
      { path: 'accounts', element: <AdminAccountsPage /> },
      { path: 'products', element: <PlaceholderPage title="基础数据维护" batch="B9" /> },
      { path: 'system', element: <PlaceholderPage title="系统管理" batch="B9" /> },
    ],
  },

  { path: '*', element: <PlaceholderPage title="页面不存在" /> },
]);