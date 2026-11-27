import { useCallback, useEffect, useState } from 'react';
import { App, Button, Form, Input, Modal, Space, Table, Typography } from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import PageState from '@/components/PageState';
import { paymentsApi } from '@/features/payments/api';
import { BizError } from '@/services/http';
import type { LimitItem } from '@/types/api';

const TYPE_LABEL: Record<string, string> = {
  TRANSFER: '转账',
  PAYMENT: '消费',
  FX: '外汇',
  CRYPTO_BUY: '加密买入',
};

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;

/**
 * 交易限额（FR-LIM-01/02，CP1）：四类限额查询 + 系统上限内自助调整（需交易密码）。
 * 调整留痕 limit_change_log + 审计；日累计口径 00:00（BR-GEN-02）。
 */
export default function LimitsPage() {
  const { message } = App.useApp();
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [limits, setLimits] = useState<LimitItem[]>([]);
  const [editFor, setEditFor] = useState<LimitItem | null>(null);
  const [perTxn, setPerTxn] = useState('');
  const [daily, setDaily] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [acting, setActing] = useState(false);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const r = await paymentsApi.limits();
      setLimits(r.list);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const openEdit = (r: LimitItem) => {
    setEditFor(r);
    setPerTxn(r.per_txn_limit);
    setDaily(r.daily_limit);
    setTradePwd('');
  };

  const submit = async () => {
    if (!editFor) return;
    if (!AMOUNT_RE.test(perTxn) || !AMOUNT_RE.test(daily))
      return message.warning('限额须为大于 0 的数字，最多两位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    setActing(true);
    try {
      await paymentsApi.updateLimit({
        txn_type: editFor.txn_type,
        per_txn_limit: perTxn,
        daily_limit: daily,
        trade_password: tradePwd,
      });
      message.success('限额已调整（留痕审计）');
      setEditFor(null);
      void load();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '调整失败，请稍后重试');
    } finally {
      setActing(false);
    }
  };

  const columns: TableProps<LimitItem>['columns'] = [
    {
      title: '交易类型',
      dataIndex: 'txn_type',
      render: (v: string) => TYPE_LABEL[v] ?? v,
    },
    {
      title: '单笔限额',
      dataIndex: 'per_txn_limit',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '日累计限额',
      dataIndex: 'daily_limit',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '今日已用',
      dataIndex: 'used_today',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '系统上限（单笔/日）',
      key: 'max',
      render: (_, r) => (
        <span>
          <AmountText value={r.per_txn_max} /> / <AmountText value={r.daily_max} />
        </span>
      ),
    },
    {
      title: '操作',
      key: 'op',
      render: (_, r) => (
        <Button size="small" disabled={!r.is_enabled} onClick={() => openEdit(r)}>
          调整
        </Button>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          交易限额
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          四类限额查询与自助调整；不得超过系统上限；调整需交易密码并留痕。
        </Typography.Paragraph>
      </div>
      <PageState loading={loading} error={error} empty={limits.length === 0} onRetry={load}>
        <Table<LimitItem>
          rowKey="txn_type"
          columns={columns}
          dataSource={limits}
          pagination={false}
          size="medium"
          scroll={{ x: 'max-content' }}
        />
      </PageState>

      <Modal
        title={`调整${TYPE_LABEL[editFor?.txn_type ?? ''] ?? ''}限额`}
        open={editFor !== null}
        onCancel={() => setEditFor(null)}
        onOk={() => void submit()}
        okText="确认调整"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label={`单笔限额（上限 ${editFor?.per_txn_max ?? ''}）`} required>
            <Input value={perTxn} onChange={(e) => setPerTxn(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label={`日累计限额（上限 ${editFor?.daily_max ?? ''}）`} required>
            <Input value={daily} onChange={(e) => setDaily(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="交易密码" required>
            <Input.Password
              value={tradePwd}
              maxLength={6}
              placeholder="6 位数字"
              onChange={(e) => setTradePwd(e.target.value.replace(/\D/g, ''))}
            />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}