import { useState } from 'react';
import { Button, ConfigProvider, Layout, Menu, Space, Tag } from 'antd';
import type { MenuProps } from 'antd';
import {
  AuditOutlined,
  BankOutlined,
  ControlOutlined,
  DashboardOutlined,
  DatabaseOutlined,
  FileSearchOutlined,
  FundProjectionScreenOutlined,
  LogoutOutlined,
  ScheduleOutlined,
  SettingOutlined,
  TeamOutlined,
} from '@ant-design/icons';
import { Outlet, useLocation, useNavigate } from 'react-router-dom';
import { useAuthStore } from '@/features/auth/store';
import { adminTheme } from '@/styles/antdTheme';

const { Header, Sider, Content, Footer } = Layout;

/**
 * 管理端导航（B3 沉稳浅色变体）：浅灰绿侧栏 + 高信息密度分组 + 克制动效。
 */
const MENU: MenuProps['items'] = [
  {
    key: 'adm-monitor',
    label: '运营监控',
    children: [
      { key: '/admin/dashboard', icon: <FundProjectionScreenOutlined />, label: '概览' },
      { key: '/admin/health', icon: <DashboardOutlined />, label: '环境自检' },
    ],
  },
  {
    key: 'adm-review',
    label: '审批与客群',
    children: [
      { key: '/admin/reviews', icon: <AuditOutlined />, label: '审核工作台' },
      { key: '/admin/users', icon: <TeamOutlined />, label: '用户管理' },
      { key: '/admin/accounts', icon: <BankOutlined />, label: '账户管理' },
    ],
  },
  {
    key: 'adm-base',
    label: '基础数据与限额',
    children: [
      { key: '/admin/products', icon: <DatabaseOutlined />, label: '基础数据维护' },
      { key: '/admin/limits', icon: <ControlOutlined />, label: '限额配置' },
    ],
  },
  {
    key: 'adm-ops',
    label: '行情、任务与审计',
    children: [
      { key: '/admin/market', icon: <SettingOutlined />, label: '行情与系统' },
      { key: '/admin/batch', icon: <ScheduleOutlined />, label: '批量任务' },
      { key: '/admin/logs', icon: <FileSearchOutlined />, label: '日志与审计' },
    ],
  },
];

const ADMIN_CRUMBS: Record<string, [string, string]> = {
  '/admin/dashboard': ['运营监控', '概览'],
  '/admin/health': ['运营监控', '环境自检'],
  '/admin/reviews': ['审批与客群', '审核工作台'],
  '/admin/users': ['审批与客群', '用户管理'],
  '/admin/accounts': ['审批与客群', '账户管理'],
  '/admin/products': ['基础数据与限额', '基础数据维护'],
  '/admin/limits': ['基础数据与限额', '限额配置'],
  '/admin/market': ['行情、任务与审计', '行情与系统'],
  '/admin/batch': ['行情、任务与审计', '批量任务'],
  '/admin/logs': ['行情、任务与审计', '日志与审计'],
};

const DEFAULT_OPEN_KEYS = ['adm-monitor', 'adm-review', 'adm-base', 'adm-ops'];

export default function AdminLayout() {
  const navigate = useNavigate();
  const { pathname } = useLocation();
  const user = useAuthStore((s) => s.user);
  const logout = useAuthStore((s) => s.logout);
  const [openKeys, setOpenKeys] = useState<string[]>(DEFAULT_OPEN_KEYS);

  const onLogout = async () => {
    await logout();
    navigate('/admin/login', { replace: true });
  };

  const [groupTitle, pageTitle] = ADMIN_CRUMBS[pathname] ?? ['管理后台', '运营控制台'];

  return (
    <ConfigProvider theme={adminTheme}>
      <Layout className="indbank-shell indbank-admin">
        <Sider className="indbank-sider" width={244} theme="light" breakpoint="lg" collapsedWidth={68}>
          <div className="indbank-brand" onClick={() => navigate('/admin/dashboard')}>
            <span className="indbank-brand-mark">i</span>
            <div>
              <div className="indbank-brand-title">IndBank Admin</div>
              <span className="indbank-brand-sub">银行工作人员后台</span>
            </div>
          </div>
          <Menu
            mode="inline"
            theme="light"
            selectedKeys={[pathname]}
            openKeys={openKeys}
            onOpenChange={setOpenKeys}
            items={MENU}
            onClick={({ key }) => navigate(key)}
            style={{ borderRight: 0, paddingInline: 8, background: 'transparent' }}
          />
        </Sider>

        <Layout style={{ background: 'transparent' }}>
          <Header className="indbank-topbar">
            <div className="indbank-crumb">
              <span>{groupTitle}</span>
              <span>/</span>
              <b>{pageTitle}</b>
            </div>
            <Tag color="#ecfad2" style={{ color: '#0f2a1d', fontWeight: 600, border: '1px solid #cde5a3', margin: 0 }}>
              银行工作人员
            </Tag>
            <Space size={12} style={{ marginLeft: 'auto' }}>
              <div className="indbank-user-chip">
                <span className="indbank-avatar">管</span>
                <span style={{ fontSize: 13, fontWeight: 700, color: 'var(--ib-ink)' }}>
                  {user ? user.username : '管理端'}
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
            IndBank 管理后台 · 数据库课程设计（任务3） · 禁止直接修改余额或删除流水
          </Footer>
        </Layout>
      </Layout>
    </ConfigProvider>
  );
}
