import { Button, Layout, Menu, Space, Typography } from 'antd';
import {
  BankOutlined,
  DollarOutlined,
  ControlOutlined,
  CreditCardOutlined,
  DashboardOutlined,
  FundOutlined,
  GlobalOutlined,
  FileAddOutlined,
  FileTextOutlined,
  IdcardOutlined,
  LineChartOutlined,
  SafetyOutlined,
  ShopOutlined,
  SwapOutlined,
  WalletOutlined,
} from '@ant-design/icons';
import { Outlet, useLocation, useNavigate } from 'react-router-dom';
import { useAuthStore } from '@/features/auth/store';

const { Header, Sider, Content, Footer } = Layout;

/**
 * 用户端导航。key 直接就是路由路径，selectedKeys 用 pathname 匹配，
 * 满足组件验收表第 1 项："用户端/管理端分离布局；当前菜单高亮；
 * 页面标题与主要操作清晰"。
 * 未实现的模块 B4~B8 逐个补上，菜单结构现在先定死，避免后期返工。
 */
const MENU = [
  { key: '/portal/health', icon: <DashboardOutlined />, label: '环境自检' },
  { key: '/portal/accounts', icon: <BankOutlined />, label: '我的账户' },
  { key: '/portal/account-open', icon: <FileAddOutlined />, label: '开户申请' },
  { key: '/portal/applications', icon: <FileTextOutlined />, label: '我的申请' },
  { key: '/portal/cards', icon: <CreditCardOutlined />, label: '我的借记卡' },
  { key: '/portal/security', icon: <SafetyOutlined />, label: '安全中心' },
  { key: '/portal/profile', icon: <IdcardOutlined />, label: '个人资料' },
  { key: '/portal/transfers', icon: <SwapOutlined />, label: '转账' },
  { key: '/portal/payments', icon: <ShopOutlined />, label: '商户消费' },
  { key: '/portal/limits', icon: <ControlOutlined />, label: '交易限额' },
  { key: '/portal/transactions', icon: <FileTextOutlined />, label: '交易记录' },
  { key: '/portal/deposits', icon: <WalletOutlined />, label: '存款业务' },
  { key: '/portal/investments', icon: <FundOutlined />, label: '理财与基金' },
  { key: '/portal/credit-cards', icon: <CreditCardOutlined />, label: '信用卡' },
  { key: '/portal/forex', icon: <GlobalOutlined />, label: '外汇兑换' },
  { key: '/portal/crypto', icon: <DollarOutlined />, label: '加密货币' },
  { key: '/portal/statistics', icon: <LineChartOutlined />, label: '统计与查询' },
];

export default function UserLayout() {
  const navigate = useNavigate();
  const { pathname } = useLocation();
  const user = useAuthStore((s) => s.user);
  const logout = useAuthStore((s) => s.logout);

  const onLogout = async () => {
    await logout();
    navigate('/login', { replace: true });
  };

  return (
    <Layout style={{ minHeight: '100vh' }}>
      <Header
        style={{
          display: 'flex',
          alignItems: 'center',
          background: '#1a4b8c',
          paddingInline: 24,
        }}
      >
        <BankOutlined style={{ color: '#fff', fontSize: 24, marginRight: 12 }} />
        <Typography.Title level={4} style={{ color: '#fff', margin: 0, lineHeight: 1 }}>
          IndBank 个人网上银行
        </Typography.Title>
        <Space size={12} style={{ marginLeft: 'auto' }}>
          <span style={{ color: 'rgba(255,255,255,.75)', fontSize: 13 }}>
            {user ? `${user.username}（${user.real_name}）` : '个人用户端'}
          </span>
          <Button size="small" ghost onClick={() => void onLogout()}>
            退出登录
          </Button>
        </Space>
      </Header>

      <Layout>
        <Sider width={220} theme="light" breakpoint="lg" collapsedWidth={64}>
          <Menu
            mode="inline"
            selectedKeys={[pathname]}
            items={MENU}
            onClick={({ key }) => navigate(key)}
            style={{ height: '100%', borderRight: 0, paddingTop: 8 }}
          />
        </Sider>

        <Content style={{ padding: 24, background: '#f5f7fa', overflow: 'auto' }}>
          <Outlet />
        </Content>
      </Layout>

      <Footer style={{ textAlign: 'center', background: '#f5f7fa', color: '#8c8c8c', padding: 12 }}>
        IndBank 个人网上银行 · 数据库课程设计（任务3） · 演示系统，不涉及真实资金
      </Footer>
    </Layout>
  );
}
