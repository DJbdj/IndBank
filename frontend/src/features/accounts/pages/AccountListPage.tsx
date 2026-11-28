import { useCallback } from 'react';
import { Button, Card, Space, Tag, Typography } from 'antd';
import { useNavigate } from 'react-router-dom';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { accountsApi } from '@/features/accounts/api';
import { formatDateTime } from '@/utils/format';
import type { AccountItem } from '@/types/api';

/**
 * 我的账户（B3 只读列表，最小闭环的「金额展示 + 脱敏」演示页）。
 * 账号由后端序列化层脱敏；金额为十进制字符串，前端不做浮点运算；
 * 可用余额 = 余额 - 冻结，由后端 SQL DECIMAL 精确计算。
 * 开户/挂失/销户等写操作在 B5 批次实现。
 */
export default function AccountListPage() {
  const navigate = useNavigate();
  const query = useCallback(
    (params: { page: number; size: number }) => accountsApi.list(params),
    [],
  );

  const columns: TableProps<AccountItem>['columns'] = [
    {
      title: '账号（脱敏）',
      dataIndex: 'account_no',
      width: 220,
      render: (v: string) => <Typography.Text code>{v}</Typography.Text>,
    },
    {
      title: '币种',
      dataIndex: 'currency_code',
      width: 80,
      render: (v: string) => <Tag>{v}</Tag>,
    },
    {
      title: '余额',
      dataIndex: 'balance',
      width: 160,
      align: 'right',
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} strong />,
    },
    {
      title: '冻结金额',
      dataIndex: 'frozen_amount',
      width: 140,
      align: 'right',
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} />,
    },
    {
      title: '可用余额',
      dataIndex: 'available_amount',
      width: 160,
      align: 'right',
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} />,
    },
    {
      title: '状态',
      dataIndex: 'status',
      width: 100,
      render: (v: string) => <StatusTag status={v} />,
    },
    {
      title: '默认',
      dataIndex: 'is_default',
      width: 80,
      render: (v: boolean) => (v ? <Tag color="blue">默认</Tag> : '—'),
    },
    {
      title: '别名',
      dataIndex: 'account_alias',
      width: 120,
      render: (v: string) => v || '—',
    },
    {
      title: '开户时间',
      dataIndex: 'opened_at',
      width: 180,
      render: (v: string) => formatDateTime(v),
    },
    {
      title: '操作',
      key: 'op',
      width: 80,
      render: (_, r) => (
        <Button size="small" onClick={() => navigate(`/portal/accounts/${r.public_id}`)}>
          详情
        </Button>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          我的账户
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          本人名下活期账户。完整账号查看需交易密码验证；金额由后端精确计算，页面仅展示。
          演示注资：进入账户「详情」→「模拟入金」（FR-ACCT-11，单笔/日累计默认 5 万）。
        </Typography.Paragraph>
      </div>
      <Card
        size="small"
        extra={
          <Button size="small" type="primary" onClick={() => navigate('/portal/account-open')}>
            开户申请
          </Button>
        }
      >
        <QueryTableShell<AccountItem>
          rowKey="public_id"
          columns={columns}
          query={query}
          emptyText="暂无账户：点右上「开户申请」选择币种提交，管理员审核通过后即可在账户详情「模拟入金」注入演示资金"
        />
      </Card>
    </Space>
  );
}