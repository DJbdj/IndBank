import { useCallback, useState } from 'react';
import { App, Button, Descriptions, Input, Modal, Select, Space, Spin, Table, Typography } from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { transfersApi } from '@/features/transfers/api';
import { TXN_LABEL } from '@/features/transfers/labels';
import { BizError } from '@/services/http';
import type { TransactionDetail, TransactionItem } from '@/types/api';

/**
 * 交易记录（B6 基础版，B8a 扩展统计前的明细底座）。
 * 筛选：类型/状态/日期区间；分页保留条件；详情回单含借贷双流水。
 */
export default function TransactionsPage() {
  const { message } = App.useApp();
  const [txnType, setTxnType] = useState<string | undefined>();
  const [status, setStatus] = useState<string | undefined>();
  const [startDate, setStartDate] = useState('');
  const [endDate, setEndDate] = useState('');
  const [refreshKey, setRefreshKey] = useState(0);
  const [detail, setDetail] = useState<TransactionDetail | null>(null);
  const [detailOpen, setDetailOpen] = useState(false);
  const [detailLoading, setDetailLoading] = useState(false);

  const query = useCallback(
    (p: { page: number; size: number }) =>
      transfersApi.list({
        ...p,
        txn_type: txnType,
        status,
        start_date: startDate || undefined,
        end_date: endDate || undefined,
      }),
    // refreshKey 必须进依赖：filterKey 只负责回第 1 页，第 1 页时 setPage(1) 不触发重查
    [txnType, status, startDate, endDate, refreshKey],
  );

  const openDetail = async (r: TransactionItem) => {
    setDetailOpen(true);
    setDetailLoading(true);
    setDetail(null);
    try {
      setDetail(await transfersApi.detail(r.public_id));
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '加载回单失败');
      setDetailOpen(false);
    } finally {
      setDetailLoading(false);
    }
  };

  const columns: TableProps<TransactionItem>['columns'] = [
    { title: '交易时间', dataIndex: 'txn_time', width: 170 },
    { title: '交易号', dataIndex: 'txn_no', width: 210 },
    {
      title: '类型',
      dataIndex: 'txn_type',
      width: 110,
      render: (v: string) => TXN_LABEL[v] ?? v,
    },
    {
      title: '金额',
      dataIndex: 'amount',
      width: 140,
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} />,
    },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '对手方（脱敏）', dataIndex: 'counterparty_snapshot', width: 180 },
    { title: '备注', dataIndex: 'remark', ellipsis: true },
    {
      title: '操作',
      width: 90,
      render: (_, r) => (
        <Button size="small" onClick={() => void openDetail(r)}>
          回单
        </Button>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          交易记录
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          本人全部资金交易；流水只追加不改不删；成功交易仅可冲正。
        </Typography.Paragraph>
      </div>
      <QueryTableShell<TransactionItem>
        rowKey="public_id"
        columns={columns}
        query={query}
        filterKey={`${txnType ?? ''}|${status ?? ''}|${startDate}|${endDate}`}
        emptyText="无匹配交易记录"
        filters={
          <Space size={8} wrap>
            <Select
              style={{ width: 140 }}
              allowClear
              placeholder="全部类型"
              value={txnType}
              onChange={(v) => setTxnType(v)}
              options={Object.entries(TXN_LABEL).map(([value, label]) => ({ value, label }))}
            />
            <Select
              style={{ width: 110 }}
              allowClear
              placeholder="全部状态"
              value={status}
              onChange={(v) => setStatus(v)}
              options={[
                { value: 'SUCCESS', label: '成功' },
                { value: 'PENDING', label: '处理中' },
                { value: 'FAILED', label: '失败' },
                { value: 'REVERSED', label: '已冲正' },
              ]}
            />
            <Input
              type="date"
              style={{ width: 150 }}
              value={startDate}
              onChange={(e) => setStartDate(e.target.value)}
            />
            <Input
              type="date"
              style={{ width: 150 }}
              value={endDate}
              onChange={(e) => setEndDate(e.target.value)}
            />
            <Button onClick={() => setRefreshKey((k) => k + 1)}>刷新</Button>
          </Space>
        }
      />
      <Modal
        title={`交易回单 ${detail?.txn_no ?? ''}`}
        open={detailOpen}
        onCancel={() => setDetailOpen(false)}
        width={720}
        footer={<Button onClick={() => setDetailOpen(false)}>关闭</Button>}
        destroyOnHidden
      >
        {detailLoading ? (
          <Spin description="加载回单…" />
        ) : detail ? (
          <Space orientation="vertical" size={12} style={{ width: '100%' }}>
            <Descriptions
              column={2}
              size="small"
              styles={{ label: { width: 110 } }}
              items={[
                { key: 'no', label: '交易号', children: detail.txn_no },
                { key: 'type', label: '类型', children: TXN_LABEL[detail.txn_type] ?? detail.txn_type },
                {
                  key: 'amount',
                  label: '金额',
                  children: <AmountText value={detail.amount} currency={detail.currency_code} strong />,
                },
                { key: 'status', label: '状态', children: <StatusTag status={detail.status} /> },
                { key: 'time', label: '交易时间', children: detail.txn_time },
                { key: 'cp', label: '对手方', children: detail.counterparty_snapshot || '—' },
                { key: 'remark', label: '备注', children: detail.remark || '—' },
              ]}
            />
            <Table
              rowKey={(r) => `${r.account_public_id}-${r.direction}`}
              size="small"
              pagination={false}
              dataSource={detail.flows}
              columns={[
                {
                  title: '借贷方向',
                  dataIndex: 'direction',
                  width: 100,
                  render: (v: string) => (v === 'DEBIT' ? '借（转出）' : '贷（转入）'),
                },
                { title: '账户（脱敏）', dataIndex: 'account_no_masked', width: 180 },
                {
                  title: '金额',
                  dataIndex: 'amount',
                  width: 130,
                  render: (v: string, r) => <AmountText value={v} currency={r.currency_code} />,
                },
                {
                  title: '交易后余额',
                  dataIndex: 'balance_after',
                  width: 140,
                  render: (v: string, r) => <AmountText value={v} currency={r.currency_code} />,
                },
                { title: '记账时间', dataIndex: 'flow_time' },
              ]}
            />
          </Space>
        ) : null}
      </Modal>
    </Space>
  );
}