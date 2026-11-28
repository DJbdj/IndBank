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
import PaymentPage from '@/features/payments/pages/PaymentPage';
import LimitsPage from '@/features/payments/pages/LimitsPage';
import DepositPage from '@/features/deposits/pages/DepositPage';
import InvestmentsPage from '@/features/investments/pages/InvestmentsPage';
import CreditCardPage from '@/features/credit-cards/pages/CreditCardPage';
import StatisticsPage from '@/features/statistics/pages/StatisticsPage';
import AdminProductsPage from '@/features/admin/pages/AdminProductsPage';
import AdminBatchPage from '@/features/admin/pages/AdminBatchPage';
import AdminLimitsPage from '@/features/admin/pages/AdminLimitsPage';
import AdminDashboardPage from '@/features/admin/pages/AdminDashboardPage';
import ForexPage from '@/features/forex/pages/ForexPage';
import CryptoPage from '@/features/crypto/pages/CryptoPage';
import AdminMarketPage from '@/features/admin/pages/AdminMarketPage';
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
  { path: '/', element: <Navigate to="/portal/accounts" replace /> },
  // 环境自检仅管理端可见（CP10 调整）：旧用户端地址重定向兼容书签
  { path: '/portal/health', element: <Navigate to="/portal/accounts" replace /> },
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
      { index: true, element: <Navigate to="/portal/accounts" replace /> },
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
      { path: 'payments', element: <PaymentPage /> },
      { path: 'limits', element: <LimitsPage /> },
      { path: 'deposits', element: <DepositPage /> },
      { path: 'investments', element: <InvestmentsPage /> },
      { path: 'credit-cards', element: <CreditCardPage /> },
      { path: 'forex', element: <ForexPage /> },
      { path: 'crypto', element: <CryptoPage /> },
      { path: 'statistics', element: <StatisticsPage /> },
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
      { path: 'dashboard', element: <AdminDashboardPage /> },
      { path: 'users', element: <AdminUsersPage /> },
      { path: 'logs', element: <AdminLogsPage /> },
      { path: 'password', element: <ForcePasswordPage /> },
      { path: 'reviews', element: <ReviewWorkbenchPage /> },
      { path: 'accounts', element: <AdminAccountsPage /> },
      { path: 'products', element: <AdminProductsPage /> },
      { path: 'batch', element: <AdminBatchPage /> },
      { path: 'limits', element: <AdminLimitsPage /> },
      { path: 'market', element: <AdminMarketPage /> },
      { path: 'health', element: <HealthPage /> },
      { path: 'system', element: <Navigate to="/admin/market" replace /> },
    ],
  },

  { path: '*', element: <PlaceholderPage title="页面不存在" /> },
]);