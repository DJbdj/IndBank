import { useCallback, useEffect, useState } from 'react';
import { App, Button, Form, Input, Modal, Space, Switch, Table, Typography } from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import PageState from '@/components/PageState';
import { adminPaymentsApi } from '@/features/payments/api';
import { BizError } from '@/services/http';
import type { AdminLimitConfigItem } from '@/types/api';

const TYPE_LABEL: Record<string, string> = {
  TRANSFER: '转账',
  PAYMENT: '消费',
  FX: '外汇',
  CRYPTO_BUY: '加密买入',
};

/**
 * 限额配置（FR-LIM-03，CP1 管理端）：默认值/系统上限维护 + 类型启停。
 * 默认值只影响新建限额行；已有用户限额不受影响；改动写审计。
 */
export default function AdminLimitsPage() {
  const { message } = App.useApp();
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [rows, setRows] = useState<AdminLimitConfigItem[]>([]);
  const [editFor, setEditFor] = useState<AdminLimitConfigItem | null>(null);
  const [perDef, setPerDef] = useState('');
  const [perMax, setPerMax] = useState('');
  const [dayDef, setDayDef] = useState('');
  const [dayMax, setDayMax] = useState('');
  const [acting, setActing] = useState(false);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const r = await adminPaymentsApi.limits();
      setRows(r.list);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const openEdit = (r: AdminLimitConfigItem) => {
    setEditFor(r);
    setPerDef(r.per_txn_default);
    setPerMax(r.per_txn_max);
    setDayDef(r.daily_default);
    setDayMax(r.daily_max);
  };

  const submit = async () => {
    if (!editFor) return;
    setActing(true);
    try {
      await adminPaymentsApi.updateLimitConfig(editFor.txn_type, {
        per_txn_default: perDef.trim(),
        per_txn_max: perMax.trim(),
        daily_default: dayDef.trim(),
        daily_max: dayMax.trim(),
      });
      message.success('限额配置已更新（留痕审计）');
      setEditFor(null);
      void load();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '更新失败');
    } finally {
      setActing(false);
    }
  };

  const toggle = async (r: AdminLimitConfigItem, enabled: boolean) => {
    setActing(true);
    try {
      await adminPaymentsApi.updateLimitConfig(r.txn_type, { is_enabled: enabled });
      message.success(enabled ? '已启用该类交易' : '已暂停该类交易');
      void load();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    } finally {
      setActing(false);
    }
  };

  const columns: TableProps<AdminLimitConfigItem>['columns'] = [
    { title: '类型', dataIndex: 'txn_type', width: 110, render: (v: string) => TYPE_LABEL[v] ?? v },
    { title: '单笔默认', dataIndex: 'per_txn_default', render: (v: string) => <AmountText value={v} /> },
    { title: '单笔上限', dataIndex: 'per_txn_max', render: (v: string) => <AmountText value={v} /> },
    { title: '日默认', dataIndex: 'daily_default', render: (v: string) => <AmountText value={v} /> },
    { title: '日上限', dataIndex: 'daily_max', render: (v: string) => <AmountText value={v} /> },
    {
      title: '启用',
      dataIndex: 'is_enabled',
      width: 90,
      render: (v: boolean, r) => (
        <Switch size="small" checked={v} loading={acting} onChange={(c) => void toggle(r, c)} />
      ),
    },
    {
      title: '操作',
      key: 'op',
      width: 90,
      render: (_, r) => (
        <Button size="small" onClick={() => openEdit(r)}>
          编辑
        </Button>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          限额配置
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          四类交易默认值与系统上限（表 4-8）；默认值只影响新建限额行；须满足 单笔默认 ≤ 单笔上限、单笔默认 ≤ 日默认 ≤ 日上限。
        </Typography.Paragraph>
      </div>
      <PageState loading={loading} error={error} empty={rows.length === 0} onRetry={load}>
        <Table<AdminLimitConfigItem>
          rowKey="txn_type"
          columns={columns}
          dataSource={rows}
          pagination={false}
          size="medium"
          scroll={{ x: 'max-content' }}
        />
      </PageState>

      <Modal
        title={`编辑「${TYPE_LABEL[editFor?.txn_type ?? ''] ?? ''}」限额配置`}
        open={editFor !== null}
        onCancel={() => setEditFor(null)}
        onOk={() => void submit()}
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="单笔默认" required>
            <Input value={perDef} onChange={(e) => setPerDef(e.target.value)} />
          </Form.Item>
          <Form.Item label="单笔上限" required>
            <Input value={perMax} onChange={(e) => setPerMax(e.target.value)} />
          </Form.Item>
          <Form.Item label="日累计默认" required>
            <Input value={dayDef} onChange={(e) => setDayDef(e.target.value)} />
          </Form.Item>
          <Form.Item label="日累计上限" required>
            <Input value={dayMax} onChange={(e) => setDayMax(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}