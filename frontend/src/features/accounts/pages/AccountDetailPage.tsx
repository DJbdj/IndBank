import { useCallback, useEffect, useState } from 'react';
import { App, Button, Card, Descriptions, Form, Input, Modal, Space, Switch, Tag, Typography } from 'antd';
import { useNavigate, useParams } from 'react-router-dom';
import AmountText from '@/components/AmountText';
import PageState from '@/components/PageState';
import StatusTag from '@/components/StatusTag';
import { accountsApi } from '@/features/accounts/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { AccountDetail } from '@/types/api';

const BIZ_LABEL: Record<string, string> = {
  UNLOSS: '解挂审核中',
  UNFREEZE: '解冻审核中',
  CLOSE_ACCOUNT: '销户审核中',
};

/**
 * 账户详情（FR-ACCT-03/04/05/09）：余额/冻结/可用（Decimal 字符串）、
 * 别名与默认账户编辑、销户申请（BR-ACC-04 条件由后端校验）、关联卡与在途审核。
 */
export default function AccountDetailPage() {
  const { id = '' } = useParams();
  const navigate = useNavigate();
  const { message } = App.useApp();
  const [data, setData] = useState<AccountDetail | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [editOpen, setEditOpen] = useState(false);
  const [closeOpen, setCloseOpen] = useState(false);
  const [submitting, setSubmitting] = useState(false);
  const [editForm] = Form.useForm();
  const [closeForm] = Form.useForm();

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      setData(await accountsApi.detail(id));
    } catch (e) {
      setData(null);
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, [id]);

  useEffect(() => {
    void load();
  }, [load]);

  const openEdit = () => {
    editForm.setFieldsValue({
      account_alias: data?.account_alias ?? '',
      is_default: data?.is_default ?? false,
    });
    setEditOpen(true);
  };

  const onEdit = async () => {
    const v = await editForm.validateFields();
    setSubmitting(true);
    try {
      await accountsApi.setDefaultAlias(id, {
        account_alias: v.account_alias || undefined,
        is_default: v.is_default,
      });
      message.success('账户设置已更新');
      setEditOpen(false);
      await load();
    } catch (e) {
      if (e instanceof BizError) message.error(e.message);
    } finally {
      setSubmitting(false);
    }
  };

  const onClose = async () => {
    const v = await closeForm.validateFields();
    setSubmitting(true);
    try {
      await accountsApi.applyClose(id, v.reason);
      message.success('销户申请已提交，审核通过后账户关闭');
      setCloseOpen(false);
      closeForm.resetFields();
      await load();
    } catch (e) {
      if (e instanceof BizError) message.error(e.message);
    } finally {
      setSubmitting(false);
    }
  };

  const items = data
    ? [
        { key: 'no', label: '账号（脱敏）', children: <Typography.Text code>{data.account_no}</Typography.Text> },
        { key: 'ccy', label: '币种', children: <Tag>{data.currency_code}</Tag> },
        { key: 'bal', label: '余额', children: <AmountText value={data.balance} currency={data.currency_code} strong /> },
        { key: 'frz', label: '冻结金额', children: <AmountText value={data.frozen_amount} currency={data.currency_code} /> },
        { key: 'avail', label: '可用余额', children: <AmountText value={data.available_amount} currency={data.currency_code} /> },
        { key: 'status', label: '状态', children: <StatusTag status={data.status} /> },
        { key: 'default', label: '默认账户', children: data.is_default ? <Tag color="blue">默认</Tag> : '—' },
        { key: 'alias', label: '别名', children: data.account_alias || '—' },
        { key: 'opened', label: '开户时间', children: formatDateTime(data.opened_at) },
        {
          key: 'card',
          label: '关联借记卡',
          children: data.card ? (
            <Space size={8}>
              <Typography.Text code>{data.card.card_no}</Typography.Text>
              <StatusTag status={data.card.status} />
            </Space>
          ) : (
            '—'
          ),
        },
        {
          key: 'pending',
          label: '在途审核',
          children: data.pending_approvals.length ? (
            <Space size={4}>
              {data.pending_approvals.map((b) => (
                <Tag color="gold" key={b}>{BIZ_LABEL[b] ?? b}</Tag>
              ))}
            </Space>
          ) : (
            '—'
          ),
        },
      ]
    : [];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          账户详情
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          金额由后端精确计算；销户须余额为零且无未结清业务（BR-ACC-04）。
        </Typography.Paragraph>
      </div>
      <PageState loading={loading} error={error} onRetry={() => void load()}>
        <Card
          size="small"
          extra={
            <Space>
              <Button size="small" onClick={openEdit}>
                别名/默认设置
              </Button>
              <Button
                size="small"
                danger
                disabled={data?.status !== 'ACTIVE' || (data?.pending_approvals.length ?? 0) > 0}
                onClick={() => setCloseOpen(true)}
              >
                销户申请
              </Button>
              <Button size="small" onClick={() => navigate('/portal/cards')}>
                查看卡片
              </Button>
            </Space>
          }
        >
          <Descriptions bordered size="small" column={1} styles={{ label: { width: 160 } }} items={items} />
        </Card>
      </PageState>

      <Modal
        title="别名与默认账户"
        open={editOpen}
        onCancel={() => setEditOpen(false)}
        onOk={() => void onEdit()}
        confirmLoading={submitting}
        okText="保存"
        destroyOnHidden
      >
        <Form form={editForm} layout="vertical">
          <Form.Item name="account_alias" label="账户别名（仅本人可见）" rules={[{ max: 32, message: '不超过 32 字' }]}>
            <Input placeholder="如：工资卡" />
          </Form.Item>
          <Form.Item name="is_default" label="设为默认账户" valuePropName="checked">
            <Switch />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title="销户申请（审核通过后关闭账户）"
        open={closeOpen}
        onCancel={() => setCloseOpen(false)}
        onOk={() => void onClose()}
        confirmLoading={submitting}
        okText="提交申请"
        destroyOnHidden
      >
        <Typography.Paragraph type="secondary">
          销户条件：余额与冻结为零、无未结清存款/理财/基金/信用卡账单、无待处理交易与申请。条件由后端校验。
        </Typography.Paragraph>
        <Form form={closeForm} layout="vertical">
          <Form.Item name="reason" label="销户原因" rules={[{ required: true, max: 128, message: '必填，不超过 128 字' }]}>
            <Input.TextArea rows={2} />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}