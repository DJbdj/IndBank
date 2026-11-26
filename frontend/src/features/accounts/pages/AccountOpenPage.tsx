import { useState } from 'react';
import { Alert, App, Button, Card, Form, Select, Space, Typography } from 'antd';
import { useNavigate } from 'react-router-dom';
import { accountsApi } from '@/features/accounts/api';
import { BizError } from '@/services/http';

/** 系统开放币种（seed 固定 6 种，DI-08） */
const CURRENCIES = [
  { value: 'CNY', label: 'CNY 人民币' },
  { value: 'USD', label: 'USD 美元' },
  { value: 'EUR', label: 'EUR 欧元' },
  { value: 'JPY', label: 'JPY 日元' },
  { value: 'GBP', label: 'GBP 英镑' },
  { value: 'HKD', label: 'HKD 港币' },
];

/**
 * 开户申请（FR-ACCT-01/02，BR-ACC-01）：同用户同币种最多一个正常或待审核账户。
 * 提交后进入审核（PENDING），管理员通过后创建账户+借记卡，初始余额 0。
 */
export default function AccountOpenPage() {
  const navigate = useNavigate();
  const { message } = App.useApp();
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const onFinish = async (values: { currency_code: string }) => {
    setSubmitting(true);
    setError(null);
    try {
      const res = await accountsApi.applyOpen(values.currency_code);
      message.success(`开户申请已提交（${res.application_no}），等待管理员审核`);
      navigate('/portal/applications');
    } catch (e) {
      setError(e instanceof BizError ? e.message : '提交失败，请稍后重试');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          开户申请
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          同一币种最多一个正常或待审核账户；审核通过后创建账户与借记卡，初始余额 0。
        </Typography.Paragraph>
      </div>
      <Card size="small" style={{ maxWidth: 480 }}>
        {error && <Alert type="error" showIcon title="提交失败" description={error} style={{ marginBottom: 16 }} />}
        <Form layout="vertical" onFinish={onFinish} disabled={submitting}>
          <Form.Item
            name="currency_code"
            label="币种"
            rules={[{ required: true, message: '请选择币种' }]}
          >
            <Select options={CURRENCIES} placeholder="选择开户币种" />
          </Form.Item>
          <Button type="primary" htmlType="submit" loading={submitting}>
            提交开户申请
          </Button>
        </Form>
      </Card>
    </Space>
  );
}