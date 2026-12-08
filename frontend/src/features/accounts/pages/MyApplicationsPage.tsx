import { useCallback, useState } from 'react';
import { Select, Space } from 'antd';
import type { TableProps } from 'antd';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { accountsApi } from '@/features/accounts/api';
import { formatDateTime } from '@/utils/format';
import type { AccountApplicationItem } from '@/types/api';

/** 我的开户申请（FR-ACCT-02）：状态/驳回理由/审核时间 */
export default function MyApplicationsPage() {
  const [status, setStatus] = useState<string | undefined>(undefined);

  const query = useCallback(
    (p: { page: number; size: number }) => accountsApi.listApplications({ ...p, status }),
    [status],
  );

  const columns: TableProps<AccountApplicationItem>['columns'] = [
    { title: '申请号', dataIndex: 'application_no', width: 200 },
    {
      title: '币种',
      dataIndex: 'currency_code',
      width: 100,
      render: (v: string) => <CurrencyBadge code={v} size={18} />,
    },
    { title: '状态', dataIndex: 'status', width: 100, render: (v: string) => <StatusTag status={v} /> },
    { title: '驳回理由', dataIndex: 'reject_reason', render: (v: string) => v || '—' },
    { title: '申请时间', dataIndex: 'applied_at', width: 170, render: (v: string) => formatDateTime(v) },
    {
      title: '审核时间',
      dataIndex: 'reviewed_at',
      width: 170,
      render: (v: string | null) => formatDateTime(v),
    },
  ];

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="我的开户申请"
        description="审核通过后账户自动生效，可在「我的账户」查看。"
      />
      <QueryTableShell<AccountApplicationItem>
        surface
        rowKey="public_id"
        columns={columns}
        query={query}
        filterKey={status ?? ''}
        emptyText="暂无开户申请"
        filters={
          <Space size={8}>
            <span>状态筛选：</span>
            <Select
              style={{ width: 140 }}
              allowClear
              placeholder="全部状态"
              value={status}
              onChange={setStatus}
              options={[
                { value: 'PENDING', label: '待审核' },
                { value: 'APPROVED', label: '已通过' },
                { value: 'REJECTED', label: '已驳回' },
                { value: 'CANCELLED', label: '已撤销' },
              ]}
            />
          </Space>
        }
      />
    </Space>
  );
}
