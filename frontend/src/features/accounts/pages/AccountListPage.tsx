import { useCallback, useState } from 'react';
import { Button, Space, Tag, Tooltip, Typography } from 'antd';
import { EyeInvisibleOutlined, EyeOutlined } from '@ant-design/icons';
import { useNavigate } from 'react-router-dom';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { accountsApi } from '@/features/accounts/api';
import { formatDateTime } from '@/utils/format';
import type { AccountItem } from '@/types/api';

/**
 * 我的账户：活期多币种总览与明细表。
 * 账号由后端序列化层脱敏；金额为十进制字符串，前端不做浮点运算；
 * 可用余额 = 余额 - 冻结，由后端 SQL DECIMAL 精确计算。
 */
export default function AccountListPage() {
  const navigate = useNavigate();
  const [masked, setMasked] = useState(false);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);
  const query = useCallback(
    (params: { page: number; size: number }) => accountsApi.list(params),
    [],
  );

  const columns: TableProps<AccountItem>['columns'] = [
    {
      title: '账号（脱敏）',
      dataIndex: 'account_no',
      width: 210,
      render: (v: string) => (
        <Typography.Text style={{ fontFamily: 'var(--ib-font-mono)', fontSize: 13 }}>{v}</Typography.Text>
      ),
    },
    {
      title: '币种',
      dataIndex: 'currency_code',
      width: 100,
      render: (v: string) => <CurrencyBadge code={v} size={18} />,
    },
    {
      title: '余额',
      dataIndex: 'balance',
      width: 160,
      align: 'right',
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} strong masked={masked} />,
    },
    {
      title: '冻结金额',
      dataIndex: 'frozen_amount',
      width: 140,
      align: 'right',
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} masked={masked} />,
    },
    {
      title: '可用余额',
      dataIndex: 'available_amount',
      width: 160,
      align: 'right',
      render: (v: string, r) => <AmountText value={v} currency={r.currency_code} masked={masked} />,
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
      width: 76,
      render: (v: boolean) => (v ? <Tag>默认</Tag> : '—'),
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
      width: 170,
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
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="我的账户"
        titleExtra={
          <Tooltip title={masked ? '显示金额' : '隐藏金额'}>
            <button
              type="button"
              className="indbank-eye-btn"
              aria-label={masked ? '显示金额' : '隐藏金额'}
              onClick={() => setMasked((m) => !m)}
            >
              {masked ? <EyeInvisibleOutlined /> : <EyeOutlined />}
            </button>
          </Tooltip>
        }
        description="本人名下多币种活期账户。金额由服务端精确计算展示；进入账户详情可设置默认账户或办理模拟入金。"
        actions={
          <>
            <Button onClick={() => navigate('/portal/forex')}>外汇兑换</Button>
            <Button onClick={() => navigate('/portal/transfers')}>转账</Button>
            <Button type="primary" onClick={() => navigate('/portal/account-open')}>
              开户申请
            </Button>
          </>
        }
      />

      {accounts.length > 0 && (
        <div className="indbank-wallet-strip" aria-label="多币种账户速览">
          {accounts.slice(0, 6).map((a) => (
            <div
              key={a.public_id}
              className="indbank-wallet-pod"
              role="button"
              tabIndex={0}
              onClick={() => navigate(`/portal/accounts/${a.public_id}`)}
              onKeyDown={(e) => {
                if (e.key === 'Enter' || e.key === ' ') navigate(`/portal/accounts/${a.public_id}`);
              }}
            >
              <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: 10 }}>
                <CurrencyBadge code={a.currency_code} size={20} />
                <StatusTag status={a.status} />
              </div>
              <div style={{ fontSize: 18 }}>
                <AmountText value={a.available_amount} currency={a.currency_code} strong animate masked={masked} />
              </div>
              <div style={{ fontSize: 12, color: 'var(--ib-ink-3)', marginTop: 4, fontFamily: 'var(--ib-font-mono)' }}>
                {a.account_alias || a.account_no}
              </div>
            </div>
          ))}
        </div>
      )}

      <QueryTableShell<AccountItem>
        surface
        rowKey="public_id"
        columns={columns}
        query={query}
        onData={(res) => setAccounts(res.list)}
        emptyText="暂无账户：点击右上角「开户申请」选择币种提交，审核通过后可在账户详情注入演示资金"
      />
    </Space>
  );
}
