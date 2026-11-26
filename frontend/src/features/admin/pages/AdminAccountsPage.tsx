import { useCallback, useState } from 'react';
import { App, Button, Input, Modal, Select, Space, Typography } from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { adminAccountsApi } from '@/features/approvals/api';
import { formatDateTime } from '@/utils/format';
import type { AdminAccountItem } from '@/types/api';

/**
 * 管理端账户管理（B5 登记 /admin/accounts）：查询 + 冻结（原因必填，即时）
 * + 发起解冻（创建 UNFREEZE 审核，审核通过后恢复，BR-ACC-05）。
 */
export default function AdminAccountsPage() {
  const { message } = App.useApp();
  const [keyword, setKeyword] = useState('');
  const [status, setStatus] = useState<string | undefined>();
  const [refreshKey, setRefreshKey] = useState(0);
  const [reasonOpen, setReasonOpen] = useState(false);
  const [reasonFor, setReasonFor] = useState<{ id: string; mode: 'freeze' | 'unfreeze' } | null>(null);
  const [reason, setReason] = useState('');
  const [acting, setActing] = useState(false);

  const query = useCallback(
    (p: { page: number; size: number }) =>
      adminAccountsApi.list({ ...p, keyword: keyword || undefined, status }),
    // refreshKey 必须进依赖：filterKey 只负责回第 1 页，第 1 页时 setPage(1) 不触发重查
    [keyword, status, refreshKey],
  );

  const openReason = (id: string, mode: 'freeze' | 'unfreeze') => {
    setReasonFor({ id, mode });
    setReason('');
    setReasonOpen(true);
  };

  const submitReason = async () => {
    if (!reasonFor) return;
    if (!reason.trim()) {
      message.warning('原因必填');
      return;
    }
    setActing(true);
    try {
      if (reasonFor.mode === 'freeze') {
        await adminAccountsApi.freeze(reasonFor.id, reason);
        message.success('已冻结（账户与卡联动）');
      } else {
        await adminAccountsApi.initUnfreeze(reasonFor.id, reason);
        message.success('解冻申请已创建，待审核通过后恢复');
      }
      setReasonOpen(false);
      setRefreshKey((k) => k + 1);
    } catch (e) {
      message.error(e instanceof Error ? e.message : '操作失败');
    } finally {
      setActing(false);
    }
  };

  const columns: TableProps<AdminAccountItem>['columns'] = [
    { title: '账号（脱敏）', dataIndex: 'account_no', width: 200 },
    { title: '用户', dataIndex: 'username', width: 120 },
    { title: '币种', dataIndex: 'currency_code', width: 70 },
    {
      title: '余额',
      dataIndex: 'balance',
      width: 140,
      align: 'right',
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} />,
    },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '开户时间', dataIndex: 'opened_at', width: 170, render: (v: string) => formatDateTime(v) },
    {
      title: '操作',
      key: 'op',
      width: 150,
      render: (_, r) => (
        <Space size={4}>
          {r.status === 'ACTIVE' && (
            <Button size="small" danger onClick={() => openReason(r.public_id, 'freeze')}>
              冻结
            </Button>
          )}
          {r.status === 'FROZEN' && (
            <Button size="small" onClick={() => openReason(r.public_id, 'unfreeze')}>
              发起解冻
            </Button>
          )}
        </Space>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          账户管理
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          冻结即时生效且原因必填；解冻须审核通过（BR-ACC-05）。冻结后禁止转出/消费/购买，允许转入/还款。
        </Typography.Paragraph>
      </div>
      <QueryTableShell<AdminAccountItem>
        rowKey="public_id"
        columns={columns}
        query={query}
        filterKey={`${keyword}|${status ?? ''}`}
        emptyText="无匹配账户"
        filters={
          <Space size={8} wrap>
            <Input.Search
              placeholder="账号/用户名"
              allowClear
              style={{ width: 200 }}
              onSearch={(v) => setKeyword(v.trim())}
            />
            <Select
              style={{ width: 130 }}
              allowClear
              placeholder="全部状态"
              value={status}
              onChange={setStatus}
              options={[
                { value: 'ACTIVE', label: '正常' },
                { value: 'FROZEN', label: '已冻结' },
                { value: 'LOST', label: '已挂失' },
                { value: 'CLOSED', label: '已销户' },
              ]}
            />
          </Space>
        }
      />

      <Modal
        title={reasonFor?.mode === 'freeze' ? '冻结账户（原因必填）' : '发起解冻（原因必填，走审核）'}
        open={reasonOpen}
        onCancel={() => setReasonOpen(false)}
        onOk={() => void submitReason()}
        confirmLoading={acting}
        okText="确认"
        destroyOnHidden
      >
        <Input.TextArea
          rows={3}
          placeholder="风险冻结/解冻原因（写审计与状态留痕）"
          value={reason}
          onChange={(e) => setReason(e.target.value)}
          maxLength={255}
        />
      </Modal>
    </Space>
  );
}