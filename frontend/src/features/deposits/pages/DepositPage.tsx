import { useCallback, useEffect, useState } from 'react';
import {
  App,
  Button,
  Form,
  Input,
  Modal,
  Select,
  Space,
  Table,
  Tabs,
  Typography,
} from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { depositsApi } from '@/features/deposits/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import { ratePercent } from '@/utils/rate';
import type {
  AccountItem,
  DepositContractItem,
  DepositProductItem,
  InterestRecordItem,
} from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;

/**
 * 存款业务（FR-DEP，CP2/C1）：产品选购 + 我的合同（到期/提前支取）+ 利息记录。
 * 到期批量结息走管理端批处理；此页手工支取同口径（单利 算头不算尾 /365）。
 */
export default function DepositPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [tab, setTab] = useState('products');

  // 产品 + 账户
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [products, setProducts] = useState<DepositProductItem[]>([]);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);

  // 存入表单
  const [buyFor, setBuyFor] = useState<DepositProductItem | null>(null);
  const [accountId, setAccountId] = useState<string>();
  const [amount, setAmount] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [acting, setActing] = useState(false);

  // 合同列表
  const [status, setStatus] = useState<string | undefined>();
  const [refreshKey, setRefreshKey] = useState(0);

  // 支取
  const [withdrawFor, setWithdrawFor] = useState<{
    row: DepositContractItem;
    mode: 'early' | 'maturity';
  } | null>(null);
  const [wPwd, setWPwd] = useState('');

  // 利息记录
  const [interestFor, setInterestFor] = useState<string | null>(null);
  const [interests, setInterests] = useState<InterestRecordItem[] | null>(null);
  const [interestLoading, setInterestLoading] = useState(false);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const [ps, acc] = await Promise.all([
        depositsApi.products(),
        accountsApi.list({ page: 1, size: 100 }),
      ]);
      setProducts(ps.list);
      setAccounts(acc.list.filter((a) => a.status === 'ACTIVE' && a.currency_code === 'CNY'));
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const query = useCallback(
    (p: { page: number; size: number }) => depositsApi.list({ ...p, status }),
    [status, refreshKey],
  );

  const openBuy = (p: DepositProductItem) => {
    setBuyFor(p);
    setAccountId(undefined);
    setAmount('');
    setTradePwd('');
  };

  const submitBuy = () => {
    if (!buyFor) return;
    if (!accountId) return message.warning('请选择扣款账户');
    if (!AMOUNT_RE.test(amount) || /^0(\.0{1,2})?$/.test(amount))
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    const acc = accounts.find((a) => a.public_id === accountId);
    confirm({
      title: '确认存入定期？',
      okText: '确认存入',
      content: (
        <Space orientation="vertical" size={4}>
          <span>产品：{buyFor.product_name}（{buyFor.term_months} 个月，年利率 {ratePercent(buyFor.annual_rate)}）</span>
          <span>扣款账户：{acc?.account_no}</span>
          <span>
            存入金额：<AmountText value={amount} strong />
          </span>
          <span>到期前支取按活期利率计息（BR-DEP-03）；到期自动本息入账。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await depositsApi.open({
            product_id: buyFor.public_id,
            account_id: accountId,
            amount,
            trade_password: tradePwd,
          });
          message.success(`存入成功：${r.contract_no}，到期日 ${r.maturity_date}`);
          setBuyFor(null);
          setRefreshKey((k) => k + 1);
          setTab('contracts');
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '存入失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const openWithdraw = (row: DepositContractItem, mode: 'early' | 'maturity') => {
    setWithdrawFor({ row, mode });
    setWPwd('');
  };

  const submitWithdraw = () => {
    if (!withdrawFor) return;
    if (!/^\d{6}$/.test(wPwd)) return message.warning('交易密码须为 6 位数字');
    const { row, mode } = withdrawFor;
    confirm({
      title: mode === 'early' ? '确认提前支取？' : '确认到期支取？',
      okText: '确认支取',
      content: (
        <Space orientation="vertical" size={4}>
          <span>合同：{row.contract_no}（{row.product_name}）</span>
          <span>
            本金：<AmountText value={row.principal} strong />
          </span>
          <span>
            {mode === 'early'
              ? '提前支取按活期利率计息，损失定期利息（BR-DEP-03）。'
              : '按合同利率与实际天数计息，本息一并入账。'}
          </span>
          <span>支取后合同结清，不可撤销。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r =
            mode === 'early'
              ? await depositsApi.earlyWithdraw(row.public_id, wPwd)
              : await depositsApi.withdraw(row.public_id, wPwd);
          message.success(`支取成功：本息合计 ${r.amount} 元（利息 ${r.interest}）`);
          setWithdrawFor(null);
          setRefreshKey((k) => k + 1);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '支取失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const openInterest = async (publicId: string) => {
    setInterestFor(publicId);
    setInterests(null);
    setInterestLoading(true);
    try {
      const r = await depositsApi.interest(publicId);
      setInterests(r.list);
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '加载利息记录失败');
      setInterestFor(null);
    } finally {
      setInterestLoading(false);
    }
  };

  const productColumns: TableProps<DepositProductItem>['columns'] = [
    { title: '产品', dataIndex: 'product_name' },
    { title: '存期（月）', dataIndex: 'term_months', width: 100 },
    {
      title: '年利率',
      dataIndex: 'annual_rate',
      width: 100,
      render: (v: string) => ratePercent(v),
    },
    {
      title: '起存金额',
      dataIndex: 'min_amount',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '操作',
      key: 'op',
      width: 100,
      render: (_, r) => (
        <Button size="small" type="primary" onClick={() => openBuy(r)}>
          存入
        </Button>
      ),
    },
  ];

  const contractColumns: TableProps<DepositContractItem>['columns'] = [
    { title: '合同号', dataIndex: 'contract_no', width: 180 },
    { title: '产品', dataIndex: 'product_name', width: 150 },
    {
      title: '本金',
      dataIndex: 'principal',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '利率',
      dataIndex: 'annual_rate',
      width: 90,
      render: (v: string) => ratePercent(v),
    },
    { title: '起息日', dataIndex: 'start_date', width: 110 },
    { title: '到期日', dataIndex: 'maturity_date', width: 110 },
    {
      title: '预计利息',
      dataIndex: 'expected_interest',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '状态',
      dataIndex: 'status',
      width: 110,
      render: (v: string) => <StatusTag status={v} />,
    },
    {
      title: '操作',
      key: 'op',
      width: 230,
      render: (_, r) => (
        <Space size={4}>
          {r.status === 'ACTIVE' && (
            <>
              <Button size="small" onClick={() => openWithdraw(r, 'maturity')}>
                到期支取
              </Button>
              <Button size="small" danger onClick={() => openWithdraw(r, 'early')}>
                提前支取
              </Button>
            </>
          )}
          <Button size="small" onClick={() => void openInterest(r.public_id)}>
            利息
          </Button>
        </Space>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          存款业务
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          整存整取定期存款；单利 算头不算尾 实际天数/365；到期批量结息或手工支取。
        </Typography.Paragraph>
      </div>
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'products',
            label: '存款产品',
            children: (
              <PageState loading={loading} error={error} empty={products.length === 0} onRetry={load}>
                <Table<DepositProductItem>
                  rowKey="public_id"
                  columns={productColumns}
                  dataSource={products}
                  pagination={false}
                  size="medium"
                  scroll={{ x: 'max-content' }}
                />
              </PageState>
            ),
          },
          {
            key: 'contracts',
            label: '我的合同',
            children: (
              <QueryTableShell<DepositContractItem>
                rowKey="public_id"
                columns={contractColumns}
                query={query}
                filterKey={status ?? ''}
                emptyText="暂无存款合同"
                filters={
                  <Select
                    style={{ width: 160 }}
                    allowClear
                    placeholder="全部状态"
                    value={status}
                    onChange={setStatus}
                    options={[
                      { value: 'ACTIVE', label: '存续中' },
                      { value: 'MATURED', label: '已到期' },
                      { value: 'EARLY_WITHDRAWN', label: '已提前支取' },
                      { value: 'CLOSED', label: '已结清' },
                    ]}
                  />
                }
              />
            ),
          },
        ]}
      />

      <Modal
        title={`存入「${buyFor?.product_name ?? ''}」`}
        open={buyFor !== null}
        onCancel={() => setBuyFor(null)}
        onOk={submitBuy}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="扣款账户（CNY）" required>
            <Select
              placeholder="选择本人正常状态人民币账户"
              value={accountId}
              onChange={setAccountId}
              options={accounts.map((a) => ({
                value: a.public_id,
                label: `${a.account_no}（可用 ${a.available_amount}）`,
              }))}
            />
          </Form.Item>
          <Form.Item label={`存入金额（起存 ${buyFor?.min_amount ?? ''}）`} required>
            <Input value={amount} placeholder="0.00" suffix="CNY" onChange={(e) => setAmount(e.target.value.trim())} />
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

      <Modal
        title={withdrawFor?.mode === 'early' ? '提前支取（按活期利率）' : '到期支取'}
        open={withdrawFor !== null}
        onCancel={() => setWithdrawFor(null)}
        onOk={submitWithdraw}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="交易密码" required>
            <Input.Password
              value={wPwd}
              maxLength={6}
              placeholder="6 位数字"
              onChange={(e) => setWPwd(e.target.value.replace(/\D/g, ''))}
            />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title="利息记录"
        open={interestFor !== null}
        onCancel={() => setInterestFor(null)}
        footer={<Button onClick={() => setInterestFor(null)}>关闭</Button>}
        width={640}
        destroyOnHidden
      >
        <PageState loading={interestLoading} empty={interests?.length === 0} emptyText="暂无利息记录">
          <Table<InterestRecordItem>
            rowKey={(r) => `${r.interest_type}-${r.period_end}`}
            columns={[
              {
                title: '类型',
                dataIndex: 'interest_type',
                render: (v: string) =>
                  v === 'DEPOSIT_MATURITY' ? '到期结息' : v === 'DEPOSIT_EARLY' ? '提前支取' : '活期季度',
              },
              { title: '计息区间', key: 'p', render: (_, r) => `${r.period_start} ~ ${r.period_end}` },
              { title: '天数', dataIndex: 'days', width: 70 },
              { title: '利率', dataIndex: 'rate', width: 100, render: (v: string) => ratePercent(v) },
              {
                title: '利息',
                dataIndex: 'interest_amount',
                render: (v: string) => <AmountText value={v} />,
              },
              { title: '入账时间', dataIndex: 'posted_at', render: (v: string | null) => formatDateTime(v) },
            ]}
            dataSource={interests ?? []}
            pagination={false}
            size="small"
            scroll={{ x: 'max-content' }}
          />
        </PageState>
      </Modal>
    </Space>
  );
}