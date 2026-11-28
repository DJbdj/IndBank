import { Button, Layout, Menu, Space, Tag, Typography } from 'antd';
import {
  AuditOutlined,
  BankOutlined,
  ControlOutlined,
  DashboardOutlined,
  DatabaseOutlined,
  FileSearchOutlined,
  FundProjectionScreenOutlined,
  ScheduleOutlined,
  SettingOutlined,
  TeamOutlined,
} from '@ant-design/icons';
import { Outlet, useLocation, useNavigate } from 'react-router-dom';
import { useAuthStore } from '@/features/auth/store';

const { Header, Sider, Content, Footer } = Layout;

/** 管理端导航，与用户端布局分离（组件验收表第 1 项） */
const MENU = [
  { key: '/admin/dashboard', icon: <FundProjectionScreenOutlined />, label: '概览' },
  { key: '/admin/users', icon: <TeamOutlined />, label: '用户管理' },
  { key: '/admin/logs', icon: <FileSearchOutlined />, label: '日志与审计' },
  { key: '/admin/reviews', icon: <AuditOutlined />, label: '审核工作台' },
  { key: '/admin/accounts', icon: <BankOutlined />, label: '账户管理' },
  { key: '/admin/products', icon: <DatabaseOutlined />, label: '基础数据维护' },
  { key: '/admin/batch', icon: <ScheduleOutlined />, label: '批量任务' },
  { key: '/admin/limits', icon: <ControlOutlined />, label: '限额配置' },
  { key: '/admin/market', icon: <SettingOutlined />, label: '行情与系统' },
  { key: '/admin/health', icon: <DashboardOutlined />, label: '环境自检' },
];

export default function AdminLayout() {
  const navigate = useNavigate();
  const { pathname } = useLocation();
  const user = useAuthStore((s) => s.user);
  const logout = useAuthStore((s) => s.logout);

  const onLogout = async () => {
    await logout();
    navigate('/admin/login', { replace: true });
  };

  return (
    <Layout style={{ minHeight: '100vh' }}>
      <Header
        style={{
          display: 'flex',
          alignItems: 'center',
          background: '#14213d',
          paddingInline: 24,
        }}
      >
        <DatabaseOutlined style={{ color: '#fff', fontSize: 22, marginRight: 12 }} />
        <Typography.Title level={4} style={{ color: '#fff', margin: 0, lineHeight: 1 }}>
          IndBank 管理后台
        </Typography.Title>
        <Tag color="gold" style={{ marginLeft: 16 }}>
          银行工作人员
        </Tag>
        <Space size={12} style={{ marginLeft: 'auto' }}>
          <span style={{ color: 'rgba(255,255,255,.75)', fontSize: 13 }}>
            {user ? user.username : '管理端'}
          </span>
          <Button size="small" ghost onClick={() => void onLogout()}>
            退出登录
          </Button>
        </Space>
      </Header>

      <Layout>
        <Sider width={220} theme="dark" breakpoint="lg" collapsedWidth={64}>
          <Menu
            mode="inline"
            theme="dark"
            selectedKeys={[pathname]}
            items={MENU}
            onClick={({ key }) => navigate(key)}
            style={{ height: '100%', borderRight: 0, paddingTop: 8 }}
          />
        </Sider>

        <Content style={{ padding: 24, background: '#f0f2f5', overflow: 'auto' }}>
          <Outlet />
        </Content>
      </Layout>

      <Footer style={{ textAlign: 'center', background: '#f0f2f5', color: '#8c8c8c', padding: 12 }}>
        IndBank 管理后台 · 数据库课程设计（任务3）
      </Footer>
    </Layout>
  );
}
