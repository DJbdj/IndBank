import { useCallback, useEffect, useState } from 'react';
import { App, Button, Checkbox, Form, Input, Modal, Select, Space, Table, Tabs, Tag, Typography } from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { wealthApi } from '@/features/investments/api';
import { BizError } from '@/services/http';
import { ratePercent } from '@/utils/rate';
import type { AccountItem, WealthPositionItem, WealthProductItem } from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;

/**
 * 理财（FR-WM，CP3/C2）：产品购买（R3 须风险确认）+ 持仓（浮动收益）+ 到期赎回。
 * 到期批量兑付走管理端批处理 WEALTH_MATURITY；此页手工赎回同口径。
 */
export default function WealthPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [tab, setTab] = useState('products');
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [products, setProducts] = useState<WealthProductItem[]>([]);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);

  const [buyFor, setBuyFor] = useState<WealthProductItem | null>(null);
  const [accountId, setAccountId] = useState<string>();
  const [amount, setAmount] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [riskConfirmed, setRiskConfirmed] = useState(false);
  const [acting, setActing] = useState(false);

  const [status, setStatus] = useState<string | undefined>('HOLDING');
  const [refreshKey, setRefreshKey] = useState(0);
  const [redeemFor, setRedeemFor] = useState<WealthPositionItem | null>(null);
  const [rPwd, setRPwd] = useState('');

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const [ps, acc] = await Promise.all([
        wealthApi.products(),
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
    (p: { page: number; size: number }) => wealthApi.positions({ ...p, status }),
    [status, refreshKey],
  );

  const openBuy = (p: WealthProductItem) => {
    setBuyFor(p);
    setAccountId(undefined);
    setAmount('');
    setTradePwd('');
    setRiskConfirmed(false);
  };

  const submitBuy = () => {
    if (!buyFor) return;
    if (!accountId) return message.warning('请选择扣款账户');
    if (!AMOUNT_RE.test(amount) || /^0(\.0{1,2})?$/.test(amount))
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    if (buyFor.risk_level === 'R3' && !riskConfirmed)
      return message.warning('R3 进取型产品须先勾选风险确认');
    const acc = accounts.find((a) => a.public_id === accountId);
    confirm({
      title: '确认购买理财？',
      okText: '确认购买',
      content: (
        <Space orientation="vertical" size={4}>
          <span>
            产品：{buyFor.product_name}（{buyFor.risk_level} / {buyFor.term_days} 天 / 预期年化{' '}
            {ratePercent(buyFor.annual_yield)}）
          </span>
          <span>扣款账户：{acc?.account_no}</span>
          <span>
            金额：<AmountText value={amount} strong />
          </span>
          <span>预期年化非承诺收益；到期前不可赎回（BR-WM-04）。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await wealthApi.buy({
            product_id: buyFor.public_id,
            account_id: accountId,
            amount,
            trade_password: tradePwd,
            risk_confirmed: buyFor.risk_level === 'R3' ? true : undefined,
          });
          message.success(`购买成功：${r.order_no}，到期日 ${r.maturity_date}`);
          setBuyFor(null);
          setRefreshKey((k) => k + 1);
          setTab('positions');
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '购买失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const submitRedeem = () => {
    if (!redeemFor) return;
    if (!/^\d{6}$/.test(rPwd)) return message.warning('交易密码须为 6 位数字');
    confirm({
      title: '确认到期赎回？',
      okText: '确认赎回',
      content: (
        <Space orientation="vertical" size={4}>
          <span>订单：{redeemFor.order_no}（{redeemFor.product_name}）</span>
          <span>
            本金：<AmountText value={redeemFor.principal} strong />
          </span>
          <span>本金与收益一并入账；赎回后订单结清，不可撤销。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await wealthApi.redeem(redeemFor.order_public_id, rPwd);
          message.success(`赎回成功：本息合计 ${r.amount} 元（收益 ${r.income}）`);
          setRedeemFor(null);
          setRefreshKey((k) => k + 1);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '赎回失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const productColumns: TableProps<WealthProductItem>['columns'] = [
    { title: '产品', dataIndex: 'product_name' },
    {
      title: '风险',
      dataIndex: 'risk_level',
      width: 80,
      render: (v: string) => <Tag color={v === 'R3' ? 'red' : v === 'R2' ? 'orange' : 'green'}>{v}</Tag>,
    },
    { title: '期限（天）', dataIndex: 'term_days', width: 100 },
    {
      title: '预期年化',
      dataIndex: 'annual_yield',
      width: 100,
      render: (v: string) => ratePercent(v),
    },
    {
      title: '起购金额',
      dataIndex: 'min_amount',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '操作',
      key: 'op',
      width: 100,
      render: (_, r) => (
        <Button size="small" type="primary" onClick={() => openBuy(r)}>
          购买
        </Button>
      ),
    },
  ];

  const positionColumns: TableProps<WealthPositionItem>['columns'] = [
    { title: '订单号', dataIndex: 'order_no', width: 170 },
    { title: '产品', dataIndex: 'product_name', width: 150 },
    {
      title: '本金',
      dataIndex: 'principal',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '年化',
      dataIndex: 'annual_yield',
      width: 90,
      render: (v: string) => ratePercent(v),
    },
    { title: '到期日', dataIndex: 'maturity_date', width: 110 },
    {
      title: '浮动/已实现收益',
      key: 'income',
      render: (_, r) =>
        r.actual_income !== null ? (
          <AmountText value={r.actual_income} />
        ) : (
          <AmountText value={r.floating_income} />
        ),
    },
    {
      title: '状态',
      dataIndex: 'status',
      width: 100,
      render: (v: string) => (v === 'HOLDING' ? <Tag color="processing">持有中</Tag> : <StatusTag status="REDEEMED" />),
    },
    {
      title: '操作',
      key: 'op',
      width: 100,
      render: (_, r) =>
        r.status === 'HOLDING' ? (
          <Button size="small" onClick={() => { setRedeemFor(r); setRPwd(''); }}>
            到期赎回
          </Button>
        ) : null,
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          理财
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          固定期限理财；预期年化非承诺收益；到期本息入账（批量或手工赎回）。
        </Typography.Paragraph>
      </div>
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'products',
            label: '理财产品',
            children: (
              <PageState loading={loading} error={error} empty={products.length === 0} onRetry={load}>
                <Table<WealthProductItem>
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
            key: 'positions',
            label: '我的持仓',
            children: (
              <QueryTableShell<WealthPositionItem>
                rowKey="order_public_id"
                columns={positionColumns}
                query={query}
                filterKey={status ?? ''}
                emptyText="暂无理财持仓"
                filters={
                  <Select
                    style={{ width: 140 }}
                    allowClear
                    placeholder="全部状态"
                    value={status}
                    onChange={setStatus}
                    options={[
                      { value: 'HOLDING', label: '持有中' },
                      { value: 'SETTLED', label: '已结清' },
                    ]}
                  />
                }
              />
            ),
          },
        ]}
      />

      <Modal
        title={`购买「${buyFor?.product_name ?? ''}」`}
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
          <Form.Item label={`购买金额（起购 ${buyFor?.min_amount ?? ''}）`} required>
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
          {buyFor?.risk_level === 'R3' && (
            <Checkbox checked={riskConfirmed} onChange={(e) => setRiskConfirmed(e.target.checked)}>
              我已知悉 R3 进取型产品风险（本金可能波动，预期年化非承诺）
            </Checkbox>
          )}
        </Form>
      </Modal>

      <Modal
        title="到期赎回"
        open={redeemFor !== null}
        onCancel={() => setRedeemFor(null)}
        onOk={submitRedeem}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="交易密码" required>
            <Input.Password
              value={rPwd}
              maxLength={6}
              placeholder="6 位数字"
              onChange={(e) => setRPwd(e.target.value.replace(/\D/g, ''))}
            />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}