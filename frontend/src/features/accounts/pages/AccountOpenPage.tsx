import { useState } from 'react';
import { Alert, App, Button, Form, Select, Space, Typography } from 'antd';
import { useNavigate } from 'react-router-dom';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import { accountsApi } from '@/features/accounts/api';
import { BizError } from '@/services/http';

/** 系统开放币种（seed 固定 6 种） */
const CURRENCIES = [
  { value: 'CNY', label: 'CNY 人民币' },
  { value: 'USD', label: 'USD 美元' },
  { value: 'EUR', label: 'EUR 欧元' },
  { value: 'JPY', label: 'JPY 日元' },
  { value: 'GBP', label: 'GBP 英镑' },
  { value: 'HKD', label: 'HKD 港币' },
];

/**
 * 开户申请（FR-ACCT-01/02）：7:5 均衡双栏布局。
 * 同用户同币种最多一个正常或待审核账户；审核通过后创建账户+借记卡，初始余额 0。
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
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="开户申请"
        description="同一币种最多持有一个正常或待审核账户；审核通过后自动创建活期账户与关联借记卡，初始余额为 0。"
      />
      <div className="indbank-work-split">
        <div className="indbank-surface-panel">
          {error && (
            <div className="indbank-alert-shake" style={{ marginBottom: 16 }}>
              <Alert type="error" showIcon title="提交失败" description={error} />
            </div>
          )}
          <Form layout="vertical" onFinish={onFinish} disabled={submitting}>
            <Form.Item
              name="currency_code"
              label="币种"
              rules={[{ required: true, message: '请选择币种' }]}
            >
              <Select options={CURRENCIES} placeholder="选择开户币种" />
            </Form.Item>
            <Button type="primary" size="large" htmlType="submit" loading={submitting}>
              提交开户申请
            </Button>
          </Form>
        </div>

        <aside className="indbank-summary-rail" aria-label="开放币种与开户说明">
          <div className="indbank-summary-rail-title">
            <span>支持的活期币种</span>
            <span style={{ fontSize: 12, fontWeight: 400, color: 'var(--ib-ink-3)' }}>共 6 种</span>
          </div>
          <div style={{ display: 'grid', gridTemplateColumns: 'repeat(2, minmax(0, 1fr))', gap: 10, marginBottom: 14 }}>
            {CURRENCIES.map((c) => (
              <div
                key={c.value}
                style={{
                  padding: '10px 12px',
                  border: '1px solid var(--ib-line-soft)',
                  borderRadius: 12,
                  background: '#ffffff',
                }}
              >
                <CurrencyBadge code={c.value} showName size={20} />
              </div>
            ))}
          </div>
          <Typography.Paragraph type="secondary" style={{ fontSize: 12, margin: 0, lineHeight: 1.65 }}>
            提交后可在「我的申请」跟踪审核进度。审核通过后系统自动分配 16 位活期账号与 19 位借记卡号。
          </Typography.Paragraph>
        </aside>
      </div>
    </Space>
  );
}
