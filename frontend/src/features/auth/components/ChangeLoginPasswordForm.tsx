import { useState } from 'react';
import { Alert, App, Button, Form, Input } from 'antd';
import { useNavigate } from 'react-router-dom';
import { authApi } from '@/features/auth/api';
import { useAuthStore } from '@/features/auth/store';
import { BizError } from '@/services/http';

/**
 * 修改登录密码表单（FR-AUTH-05）。
 * 后端成功后撤销该用户【全部】会话（表 8-7）→ 前端清登录态并跳登录页重登。
 * 复用于：安全中心「密码管理」Tab 与首登/重置后的强制改密页。
 * 密码仅存表单内存状态，提交后清空，不落 storage（报告 8.2 前端纪律）。
 */
export default function ChangeLoginPasswordForm() {
  const [form] = Form.useForm();
  const navigate = useNavigate();
  const { message } = App.useApp();
  const clear = useAuthStore((s) => s.clear);
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const onFinish = async (values: {
    old_password: string;
    new_password: string;
    confirm_password: string;
  }) => {
    setSubmitting(true);
    setError(null);
    try {
      await authApi.changePassword(values);
      form.resetFields();
      message.success('密码已修改，所有会话已失效，请重新登录');
      clear();
      navigate('/login', { replace: true });
    } catch (e) {
      setError(e instanceof BizError ? e.message : '修改失败，请稍后重试');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <Form form={form} layout="vertical" onFinish={onFinish} disabled={submitting} style={{ maxWidth: 420 }}>
      {error && <Alert type="error" showIcon title="修改失败" description={error} style={{ marginBottom: 16 }} />}
      <Form.Item
        name="old_password"
        label="原登录密码"
        rules={[{ required: true, message: '请输入原登录密码' }]}
      >
        <Input.Password autoComplete="current-password" />
      </Form.Item>
      <Form.Item
        name="new_password"
        label="新登录密码"
        rules={[
          { required: true, message: '请输入新密码' },
          {
            validator: (_, v: string) =>
              !v || (v.length >= 8 && v.length <= 20 && /[A-Za-z]/.test(v) && /\d/.test(v))
                ? Promise.resolve()
                : Promise.reject(new Error('须为 8-20 位且同时包含字母与数字')),
          },
        ]}
      >
        <Input.Password autoComplete="new-password" />
      </Form.Item>
      <Form.Item
        name="confirm_password"
        label="确认新密码"
        dependencies={['new_password']}
        rules={[
          { required: true, message: '请再次输入新密码' },
          ({ getFieldValue }) => ({
            validator: (_, v) =>
              !v || v === getFieldValue('new_password')
                ? Promise.resolve()
                : Promise.reject(new Error('两次输入的新密码不一致')),
          }),
        ]}
      >
        <Input.Password autoComplete="new-password" />
      </Form.Item>
      <Button type="primary" htmlType="submit" loading={submitting}>
        修改密码并重新登录
      </Button>
    </Form>
  );
}