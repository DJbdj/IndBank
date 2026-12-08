import { useState } from 'react';
import { Button, Layout, Menu, Space } from 'antd';
import type { MenuProps } from 'antd';
import {
  BankOutlined,
  ControlOutlined,
  CreditCardOutlined,
  DollarOutlined,
  FileAddOutlined,
  FileTextOutlined,
  FundOutlined,
  GlobalOutlined,
  IdcardOutlined,
  LineChartOutlined,
  LogoutOutlined,
  SafetyOutlined,
  SendOutlined,
  ShopOutlined,
  SwapOutlined,
  WalletOutlined,
} from '@ant-design/icons';
import { Outlet, useLocation, useNavigate } from 'react-router-dom';
import { useAuthStore } from '@/features/auth/store';

const { Header, Sider, Content, Footer } = Layout;

/**
 * 用户端分组导航（对齐 Wise Web App 极简纯白侧栏 + 胶囊导航项）：
 * 6 组可折叠（总览 / 转账与支付 / 账户与卡 / 投资 / 外汇与加密 / 安全与设置），
 * 覆盖全部 16 个已实现用户端入口，当前菜单高亮 + 顶栏面包屑实时联动。
 */
const MENU: MenuProps['items'] = [
  {
    key: 'grp-overview',
    label: '总览',
    children: [
      { key: '/portal/accounts', icon: <BankOutlined />, label: '我的账户' },
      { key: '/portal/statistics', icon: <LineChartOutlined />, label: '统计与查询' },
    ],
  },
  {
    key: 'grp-transfer',
    label: '转账与支付',
    children: [
      { key: '/portal/transfers', icon: <SwapOutlined />, label: '转账' },
      { key: '/portal/payments', icon: <ShopOutlined />, label: '商户消费' },
      { key: '/portal/transactions', icon: <FileTextOutlined />, label: '交易记录' },
      { key: '/portal/limits', icon: <ControlOutlined />, label: '交易限额' },
    ],
  },
  {
    key: 'grp-cards',
    label: '账户与卡',
    children: [
      { key: '/portal/cards', icon: <CreditCardOutlined />, label: '我的借记卡' },
      { key: '/portal/credit-cards', icon: <CreditCardOutlined />, label: '信用卡' },
      { key: '/portal/account-open', icon: <FileAddOutlined />, label: '开户申请' },
      { key: '/portal/applications', icon: <FileTextOutlined />, label: '我的申请' },
    ],
  },
  {
    key: 'grp-invest',
    label: '投资（存款·理财·基金）',
    children: [
      { key: '/portal/deposits', icon: <WalletOutlined />, label: '存款业务' },
      { key: '/portal/investments', icon: <FundOutlined />, label: '理财与基金' },
    ],
  },
  {
    key: 'grp-fx-crypto',
    label: '外汇与加密',
    children: [
      { key: '/portal/forex', icon: <GlobalOutlined />, label: '外汇兑换' },
      { key: '/portal/crypto', icon: <DollarOutlined />, label: '加密货币' },
    ],
  },
  {
    key: 'grp-security',
    label: '安全与设置',
    children: [
      { key: '/portal/security', icon: <SafetyOutlined />, label: '安全中心' },
      { key: '/portal/profile', icon: <IdcardOutlined />, label: '个人资料' },
    ],
  },
];

const ROUTE_CRUMBS: Record<string, [string, string]> = {
  '/portal/accounts': ['总览', '我的账户'],
  '/portal/statistics': ['总览', '统计与查询'],
  '/portal/transfers': ['转账与支付', '转账'],
  '/portal/payments': ['转账与支付', '商户消费'],
  '/portal/transactions': ['转账与支付', '交易记录'],
  '/portal/limits': ['转账与支付', '交易限额'],
  '/portal/cards': ['账户与卡', '我的借记卡'],
  '/portal/credit-cards': ['账户与卡', '信用卡'],
  '/portal/account-open': ['账户与卡', '开户申请'],
  '/portal/applications': ['账户与卡', '我的申请'],
  '/portal/deposits': ['投资（存款·理财·基金）', '存款业务'],
  '/portal/investments': ['投资（存款·理财·基金）', '理财与基金'],
  '/portal/forex': ['外汇与加密', '外汇兑换'],
  '/portal/crypto': ['外汇与加密', '加密货币'],
  '/portal/security': ['安全与设置', '安全中心'],
  '/portal/profile': ['安全与设置', '个人资料'],
};

const DEFAULT_OPEN_KEYS = ['grp-overview', 'grp-transfer', 'grp-cards', 'grp-fx-crypto'];

export default function UserLayout() {
  const navigate = useNavigate();
  const { pathname } = useLocation();
  const user = useAuthStore((s) => s.user);
  const logout = useAuthStore((s) => s.logout);
  const [openKeys, setOpenKeys] = useState<string[]>(DEFAULT_OPEN_KEYS);
  const [collapsed, setCollapsed] = useState(false);

  const onLogout = async () => {
    await logout();
    navigate('/login', { replace: true });
  };

  const selectedKey = pathname.startsWith('/portal/accounts/') ? '/portal/accounts' : pathname;
  const [groupTitle, pageTitle] = ROUTE_CRUMBS[selectedKey] ?? ['个人网银', '账户详情'];
  const avatarChar = (user?.real_name || user?.username || '用').slice(0, 1);

  return (
    <Layout className="indbank-shell indbank-user">
      <Sider
        className="indbank-sider"
        width={256}
        theme="light"
        breakpoint="lg"
        collapsedWidth={68}
        onCollapse={setCollapsed}
      >
        <div className="indbank-brand" onClick={() => navigate('/portal/accounts')}>
          <span className="indbank-brand-mark" aria-hidden="true">
            <svg width="18" height="18" viewBox="0 0 24 24" fill="none">
              <path d="M5.5 19L10.4 5h5.1l-2.3 6.5h6.1l-1.3 3.7h-6.1L10.6 19H5.5Z" fill="currentColor" />
            </svg>
          </span>
          {!collapsed && (
            <div>
              <div className="indbank-brand-title">IndBank</div>
              <span className="indbank-brand-sub">个人网上银行</span>
            </div>
          )}
        </div>

        <div className="indbank-sider-cta">
          <Button
            type="primary"
            block={!collapsed}
            shape={collapsed ? 'circle' : 'round'}
            icon={<SendOutlined />}
            aria-label="发起转账"
            onClick={() => navigate('/portal/transfers')}
          >
            {collapsed ? null : '发起转账'}
          </Button>
        </div>

        <Menu
          mode="inline"
          selectedKeys={[selectedKey]}
          openKeys={collapsed ? [] : openKeys}
          onOpenChange={setOpenKeys}
          items={MENU}
          onClick={({ key }) => navigate(key)}
          style={{ borderRight: 0, paddingInline: 10, background: 'transparent' }}
        />
      </Sider>

      <Layout style={{ background: 'transparent' }}>
        <Header className="indbank-topbar">
          <div className="indbank-crumb">
            <span>{groupTitle}</span>
            <span style={{ opacity: 0.45 }}>/</span>
            <b>{pageTitle}</b>
          </div>
          <Space size={12} style={{ marginLeft: 'auto' }}>
            <div className="indbank-user-chip">
              <span className="indbank-avatar">{avatarChar}</span>
              <span style={{ fontSize: 13, fontWeight: 700, color: 'var(--ib-ink)' }}>
                {user ? `${user.real_name || user.username}` : '个人用户端'}
                {user ? (
                  <span style={{ marginLeft: 6, fontWeight: 500, color: 'var(--ib-ink-3)', fontSize: 12 }}>
                    {user.username}
                  </span>
                ) : null}
              </span>
            </div>
            <Button size="small" icon={<LogoutOutlined />} onClick={() => void onLogout()}>
              退出登录
            </Button>
          </Space>
        </Header>

        <Content style={{ overflow: 'auto' }}>
          <div className="indbank-content">
            <div key={pathname} className="indbank-page-enter">
              <Outlet />
            </div>
          </div>
        </Content>

        <Footer className="indbank-footer">
          IndBank 个人网上银行 · 数据库课程设计（任务3） · 演示系统，不涉及真实资金
        </Footer>
      </Layout>
    </Layout>
  );
}
