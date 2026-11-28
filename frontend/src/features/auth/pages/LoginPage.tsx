import { useState } from 'react';
import { Alert, App, Button, Card, Form, Input, Space, Typography } from 'antd';
import { LockOutlined, UserOutlined } from '@ant-design/icons';
import { useNavigate } from 'react-router-dom';
import { useAuthStore } from '@/features/auth/store';
import { BizError } from '@/services/http';
import type { Endpoint } from '@/types/api';

/**
 * 登录页（B3 最小闭环入口，用户端 /login 与管理端 /admin/login 共用）。
 * 双端入口隔离（DF-27）：普通用户凭据不能登录管理端，后端校验。
 * 提交期间禁用按钮；失败给明确原因（组件验收表第 2、3 项）。
 */
export default function LoginPage({ endpoint }: { endpoint: Endpoint }) {
  const navigate = useNavigate();
  // antd v6：静态 message 不消费主题上下文，统一走 App.useApp()
  const { message } = App.useApp();
  const login = useAuthStore((s) => s.login);
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const isAdmin = endpoint === 'ADMIN';

  const onFinish = async (values: { username: string; password: string }) => {
    setSubmitting(true);
    setError(null);
    try {
      const user = await login(values.username, values.password, endpoint);
      message.success(`欢迎，${user.username}`);
      if (user.must_change_password) {
        navigate(isAdmin ? '/admin/password' : '/portal/password', { replace: true });
        return;
      }
      navigate(isAdmin ? '/admin/dashboard' : '/portal/accounts', { replace: true });
    } catch (e) {
      setError(e instanceof BizError ? e.message : '登录失败，请稍后重试');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <div
      style={{
        minHeight: '100vh',
        display: 'flex',
        alignItems: 'center',
        justifyContent: 'center',
        background: isAdmin ? '#14213d' : '#1a4b8c',
        padding: 24,
      }}
    >
      <Card style={{ width: 400, maxWidth: '100%' }}>
        <Space orientation="vertical" size={16} style={{ width: '100%' }}>
          <div style={{ textAlign: 'center' }}>
            <Typography.Title level={3} style={{ margin: 0 }}>
              IndBank {isAdmin ? '管理后台' : '个人网上银行'}
            </Typography.Title>
            <Typography.Text type="secondary">
              {isAdmin ? '银行工作人员入口' : '个人用户入口'} · 演示系统，不涉及真实资金
            </Typography.Text>
          </div>

          {error && <Alert type="error" showIcon title="登录失败" description={error} />}

          <Form
            layout="vertical"
            onFinish={onFinish}
            disabled={submitting}
            initialValues={{ username: '', password: '' }}
          >
            <Form.Item
              name="username"
              label="用户名 / 手机号"
              rules={[{ required: true, message: '请输入用户名或手机号' }]}
            >
              <Input prefix={<UserOutlined />} placeholder="用户名或手机号" autoComplete="username" />
            </Form.Item>
            <Form.Item
              name="password"
              label="登录密码"
              rules={[{ required: true, message: '请输入登录密码' }]}
            >
              <Input.Password
                prefix={<LockOutlined />}
                placeholder="登录密码"
                autoComplete="current-password"
              />
            </Form.Item>
            <Button type="primary" htmlType="submit" block loading={submitting}>
              登 录
            </Button>
          </Form>

          <Typography.Text type="secondary" style={{ fontSize: 12 }}>
            演示账号：{isAdmin ? 'admin / Admin@12345（首登须改密）' : 'demo_a 或 demo_b / Demo@12345'}
          </Typography.Text>
          {!isAdmin && (
            <Space size={16}>
              <Typography.Link style={{ fontSize: 12 }} onClick={() => navigate('/register')}>
                没有账号？立即注册
              </Typography.Link>
              <Typography.Link style={{ fontSize: 12 }} onClick={() => navigate('/admin/login')}>
                银行工作人员？前往管理端登录
              </Typography.Link>
            </Space>
          )}
        </Space>
      </Card>
    </div>
  );
}