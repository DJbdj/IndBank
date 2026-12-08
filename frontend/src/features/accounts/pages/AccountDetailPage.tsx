import { useCallback, useEffect, useState } from 'react';
import { App, Button, Card, Descriptions, Form, Input, Modal, Space, Switch, Tag, Typography } from 'antd';
import { CreditCardOutlined, PlusOutlined, SettingOutlined } from '@ant-design/icons';
import { useNavigate, useParams } from 'react-router-dom';
import AmountText from '@/components/AmountText';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import StatusTag from '@/components/StatusTag';
import { accountsApi } from '@/features/accounts/api';
import { paymentsApi } from '@/features/payments/api';
import { useConfirmAction } from '@/components/ConfirmAction';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { AccountDetail } from '@/types/api';

const BIZ_LABEL: Record<string, string> = {
  UNLOSS: '解挂审核中',
  UNFREEZE: '解冻审核中',
  CLOSE_ACCOUNT: '销户审核中',
};

/**
 * 账户详情（FR-ACCT-03/04/05/09，对齐 Wise /balances 详情 Hero）：
 * 余额/冻结/可用（Decimal 字符串）、别名与默认账户编辑、销户申请、关联卡与在途审核。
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
  const [depositOpen, setDepositOpen] = useState(false);
  const [depositAmount, setDepositAmount] = useState('');
  const [submitting, setSubmitting] = useState(false);
  const [editForm] = Form.useForm();
  const [closeForm] = Form.useForm();
  const confirm = useConfirmAction();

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

  /** 模拟入金（FR-ACCT-11，CP1）：演示资金注入，单笔/日累计限额后端校验 */
  const onDemoDeposit = () => {
    if (!/^\d{1,16}(\.\d{1,2})?$/.test(depositAmount) || /^0(\.0{1,2})?$/.test(depositAmount)) {
      message.warning('金额须为大于 0 的数字，最多两位小数');
      return;
    }
    confirm({
      title: '确认模拟入金？',
      okText: '确认入金',
      danger: false,
      content: (
        <Space orientation="vertical" size={4}>
          <span>入账账户：{data?.account_no}（{data?.currency_code}）</span>
          <span>
            金额：<AmountText value={depositAmount} currency={data?.currency_code} strong />
          </span>
          <span>演示功能：单笔/日累计限额由系统参数控制（默认 5 万/5 万）。</span>
        </Space>
      ),
      onOk: async () => {
        setSubmitting(true);
        try {
          const r = await paymentsApi.simulatedDeposit(id, { amount: depositAmount });
          message.success(`入金成功：${r.txn_no}，余额 ${r.balance_after}`);
          setDepositOpen(false);
          setDepositAmount('');
          await load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '入金失败，请稍后重试');
        } finally {
          setSubmitting(false);
        }
      },
    });
  };

  const items = data
    ? [
        { key: 'no', label: '账号（脱敏）', children: <Typography.Text code>{data.account_no}</Typography.Text> },
        { key: 'ccy', label: '币种', children: <CurrencyBadge code={data.currency_code} showName size={20} /> },
        { key: 'bal', label: '余额', children: <AmountText value={data.balance} currency={data.currency_code} strong /> },
        { key: 'frz', label: '冻结金额', children: <AmountText value={data.frozen_amount} currency={data.currency_code} /> },
        { key: 'avail', label: '可用余额', children: <AmountText value={data.available_amount} currency={data.currency_code} /> },
        { key: 'status', label: '状态', children: <StatusTag status={data.status} /> },
        {
          key: 'default',
          label: '默认账户',
          children: data.is_default ? <Tag color="#e9f7e1" style={{ color: '#163300', fontWeight: 600 }}>默认</Tag> : '—',
        },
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
    <Space orientation="vertical" size={22} style={{ width: '100%' }}>
      <PageHeader
        title="账户详情"
        description="金额由后端精确计算展示；申请销户须保持余额为零且无未结清业务。"
      />
      <PageState loading={loading} error={error} onRetry={() => void load()}>
        <Space orientation="vertical" size={18} style={{ width: '100%' }}>
          {data && (
            <section className="indbank-wise-hero" aria-label="账户余额概览">
              <div className="indbank-wise-hero-top">
                <Space orientation="vertical" size={8}>
                  <Space size={10} align="center">
                    <CurrencyBadge code={data.currency_code} showName size={36} />
                    <StatusTag status={data.status} />
                    {data.is_default && (
                      <Tag color="#e9f7e1" style={{ color: '#163300', fontWeight: 600, margin: 0 }}>
                        默认账户
                      </Tag>
                    )}
                  </Space>
                  <div>
                    <div className="indbank-wise-hero-label">可用余额</div>
                    <div style={{ fontSize: 34, lineHeight: 1.15, marginTop: 4 }}>
                      <AmountText value={data.available_amount} currency={data.currency_code} strong animate />
                    </div>
                  </div>
                  <Space size={18} wrap style={{ fontSize: 13, color: 'var(--ib-ink-2)' }}>
                    <span>
                      账户总额：<AmountText value={data.balance} currency={data.currency_code} />
                    </span>
                    <span>
                      冻结金额：<AmountText value={data.frozen_amount} currency={data.currency_code} />
                    </span>
                    <span style={{ fontFamily: 'var(--ib-font-mono)' }}>{data.account_no}</span>
                  </Space>
                </Space>
              </div>
              <div className="indbank-wise-hero-actions">
                <Button
                  type="primary"
                  icon={<PlusOutlined />}
                  disabled={data.status !== 'ACTIVE'}
                  onClick={() => { setDepositOpen(true); setDepositAmount(''); }}
                >
                  模拟入金
                </Button>
                <Button className="indbank-wise-pill-soft" icon={<SettingOutlined />} onClick={openEdit}>
                  别名/默认设置
                </Button>
                <Button icon={<CreditCardOutlined />} onClick={() => navigate('/portal/cards')}>
                  查看卡片
                </Button>
                <Button
                  danger
                  disabled={data.status !== 'ACTIVE' || data.pending_approvals.length > 0}
                  onClick={() => setCloseOpen(true)}
                >
                  销户申请
                </Button>
              </div>
            </section>
          )}

          <Card size="small" title="账户基础信息">
            <Descriptions bordered size="small" column={1} styles={{ label: { width: 160 } }} items={items} />
          </Card>
        </Space>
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
        title="模拟入金（演示）"
        open={depositOpen}
        onCancel={() => setDepositOpen(false)}
        onOk={onDemoDeposit}
        confirmLoading={submitting}
        okText="下一步：确认"
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label={`金额（${data?.currency_code ?? ''}）`} required>
            <Input
              value={depositAmount}
              placeholder="0.00"
              suffix={data?.currency_code}
              onChange={(e) => setDepositAmount(e.target.value.trim())}
            />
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
