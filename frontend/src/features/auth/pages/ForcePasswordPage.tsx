import { Alert, Card, Space, Tag, Typography } from 'antd';
import ChangeLoginPasswordForm from '@/features/auth/components/ChangeLoginPasswordForm';

/**
 * 强制改密页（管理员首登 / 管理员重置后，must_change_password=1）。
 * 后端 AuthFilter 在此期间仅放行改密/退出/查看资料；
 * 改密成功 → 全部会话失效 → 跳登录页重登。
 */
export default function ForcePasswordPage() {
  return (
    <div
      style={{
        minHeight: '100vh',
        display: 'flex',
        alignItems: 'center',
        justifyContent: 'center',
        background: 'var(--ib-paper)',
        padding: 24,
      }}
    >
      <Card className="indbank-auth-card" style={{ maxWidth: 480 }}>
        <Space orientation="vertical" size={16} style={{ width: '100%' }}>
          <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between' }}>
            <div className="indbank-brand" style={{ padding: 0, cursor: 'default' }}>
              <span className="indbank-brand-mark" aria-hidden="true">
                <svg width="18" height="18" viewBox="0 0 24 24" fill="none">
                  <path d="M5.5 19L10.4 5h5.1l-2.3 6.5h6.1l-1.3 3.7h-6.1L10.6 19H5.5Z" fill="currentColor" />
                </svg>
              </span>
              <span className="indbank-brand-title">IndBank</span>
            </div>
            <Tag color="warning" className="indbank-pill-tag">
              安全校验
            </Tag>
          </div>
          <Typography.Title level={4} style={{ margin: 0 }}>
            修改初始密码
          </Typography.Title>
          <Alert
            type="warning"
            showIcon
            title="须先修改初始密码"
            description="您的账号处于首登强制改密状态（管理员初始密码或重置临时密码）。修改完成前无法办理其他业务。"
          />
          <ChangeLoginPasswordForm />
        </Space>
      </Card>
    </div>
  );
}
