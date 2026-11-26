import { useState } from 'react';
import { Alert, App, Button, Form, Input } from 'antd';
import { authApi } from '@/features/auth/api';
import { BizError } from '@/services/http';

/**
 * 交易密码设置/修改表单（FR-AUTH-06）。
 * hasTrade=false → 首设：验证登录密码；true → 修改：验证原交易密码。
 * 6 位数字、不能与登录密码相同（后端校验）；5 次错误锁 30 分钟。
 */
export default function TradePasswordForm({
  hasTrade,
  onDone,
}: {
  hasTrade: boolean;
  onDone: () => void;
}) {
  const [form] = Form.useForm();
  const { message } = App.useApp();
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const onFinish = async (values: {
    new_trade_password: string;
    login_password?: string;
    old_trade_password?: string;
  }) => {
    setSubmitting(true);
    setError(null);
    try {
      const res = await authApi.changeTradePassword(values);
      form.resetFields();
      message.success(res.mode === 'set' ? '交易密码设置成功' : '交易密码修改成功');
      onDone();
    } catch (e) {
      setError(e instanceof BizError ? e.message : '操作失败，请稍后重试');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <Form form={form} layout="vertical" onFinish={onFinish} disabled={submitting} style={{ maxWidth: 420 }}>
      {error && <Alert type="error" showIcon title="操作失败" description={error} style={{ marginBottom: 16 }} />}
      {hasTrade ? (
        <Form.Item
          name="old_trade_password"
          label="原交易密码"
          rules={[{ required: true, message: '请输入原交易密码' }]}
        >
          <Input.Password maxLength={6} autoComplete="off" />
        </Form.Item>
      ) : (
        <Form.Item
          name="login_password"
          label="登录密码（首次设置须验证）"
          rules={[{ required: true, message: '请输入登录密码' }]}
        >
          <Input.Password autoComplete="current-password" />
        </Form.Item>
      )}
      <Form.Item
        name="new_trade_password"
        label="新交易密码（6 位数字）"
        rules={[
          { required: true, message: '请输入新交易密码' },
          { pattern: /^\d{6}$/, message: '交易密码须为 6 位数字' },
        ]}
      >
        <Input.Password maxLength={6} autoComplete="off" />
      </Form.Item>
      <Button type="primary" htmlType="submit" loading={submitting}>
        {hasTrade ? '修改交易密码' : '设置交易密码'}
      </Button>
    </Form>
  );
}