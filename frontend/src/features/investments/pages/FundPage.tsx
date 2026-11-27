import { useCallback, useEffect, useState } from 'react';
import { App, Button, Form, Input, Modal, Select, Space, Table, Tabs, Typography } from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { fundsApi } from '@/features/investments/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { AccountItem, FundItem, FundOrderItem, FundPositionItem } from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;
const UNITS_RE = /^\d{1,14}(\.\d{1,4})?$/;

/**
 * 基金（FR-FUND，CP3/C2）：列表 + 净值走势 + 申购/赎回（T+0 模拟即时确认）
 * + 持仓（移动加权成本/浮动收益）+ 订单。净值/份额全程 Decimal 字符串。
 */
export default function FundPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [tab, setTab] = useState('funds');
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [funds, setFunds] = useState<FundItem[]>([]);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);

  // 交易表单
  const [tradeFor, setTradeFor] = useState<{ fund: FundItem; direction: 'SUBSCRIBE' | 'REDEEM' } | null>(null);
  const [accountId, setAccountId] = useState<string>();
  const [amount, setAmount] = useState('');
  const [units, setUnits] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [acting, setActing] = useState(false);

  // 净值走势
  const [navFor, setNavFor] = useState<FundItem | null>(null);
  const [navList, setNavList] = useState<{ nav_date: string; unit_nav: string }[]>([]);
  const [navLoading, setNavLoading] = useState(false);

  // 持仓/订单筛选
  const [posStatus, setPosStatus] = useState<string | undefined>('HOLDING');
  const [orderDir, setOrderDir] = useState<string | undefined>();
  const [refreshKey, setRefreshKey] = useState(0);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const [fs, acc] = await Promise.all([
        fundsApi.list(),
        accountsApi.list({ page: 1, size: 100 }),
      ]);
      setFunds(fs.list);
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

  const posQuery = useCallback(
    (p: { page: number; size: number }) => fundsApi.positions({ ...p, status: posStatus }),
    [posStatus, refreshKey],
  );
  const orderQuery = useCallback(
    (p: { page: number; size: number }) => fundsApi.orders({ ...p, direction: orderDir }),
    [orderDir, refreshKey],
  );

  const openTrade = (fund: FundItem, direction: 'SUBSCRIBE' | 'REDEEM') => {
    setTradeFor({ fund, direction });
    setAccountId(undefined);
    setAmount('');
    setUnits('');
    setTradePwd('');
  };

  const openNav = async (fund: FundItem) => {
    setNavFor(fund);
    setNavList([]);
    setNavLoading(true);
    try {
      const r = await fundsApi.nav(fund.fund_code, 90);
      setNavList(r.list);
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '加载净值失败');
      setNavFor(null);
    } finally {
      setNavLoading(false);
    }
  };

  const submitTrade = () => {
    if (!tradeFor) return;
    const { fund, direction } = tradeFor;
    if (!accountId) return message.warning('请选择账户');
    if (direction === 'SUBSCRIBE' && (!AMOUNT_RE.test(amount) || /^0(\.0{1,2})?$/.test(amount)))
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (direction === 'REDEEM' && (!UNITS_RE.test(units) || /^0(\.0{1,4})?$/.test(units)))
      return message.warning('份额须为大于 0 的数字，最多四位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    const acc = accounts.find((a) => a.public_id === accountId);
    confirm({
      title: direction === 'SUBSCRIBE' ? '确认申购？' : '确认赎回？',
      okText: direction === 'SUBSCRIBE' ? '确认申购' : '确认赎回',
      content: (
        <Space orientation="vertical" size={4}>
          <span>基金：{fund.fund_name}（{fund.fund_code}）</span>
          <span>最新净值：{fund.latest_nav ?? '—'}（{fund.nav_date ?? ''}）</span>
          <span>账户：{acc?.account_no}</span>
          {direction === 'SUBSCRIBE' ? (
            <span>
              申购金额：<AmountText value={amount} strong />（份额按成交净值折算，4 位截断）
            </span>
          ) : (
            <span>赎回份额：{units}（到账按成交净值折算，2 位四舍五入）</span>
          )}
          <span>T+0 模拟即时确认，成交后不可撤销。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await fundsApi.order({
            fund_code: fund.fund_code,
            account_id: accountId,
            direction,
            amount: direction === 'SUBSCRIBE' ? amount : undefined,
            units: direction === 'REDEEM' ? units : undefined,
            trade_password: tradePwd,
          });
          message.success(
            direction === 'SUBSCRIBE'
              ? `申购成功：${r.order_no}，确认份额 ${r.units}`
              : `赎回成功：${r.order_no}，到账 ${r.amount} 元`,
          );
          setTradeFor(null);
          setRefreshKey((k) => k + 1);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '交易失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const fundColumns: TableProps<FundItem>['columns'] = [
    { title: '代码', dataIndex: 'fund_code', width: 90 },
    { title: '名称', dataIndex: 'fund_name' },
    { title: '类型', dataIndex: 'fund_type', width: 90 },
    { title: '风险', dataIndex: 'risk_level', width: 70 },
    {
      title: '最新净值',
      dataIndex: 'latest_nav',
      width: 110,
      render: (v: string | null) => (v === null ? '—' : v),
    },
    { title: '净值日期', dataIndex: 'nav_date', width: 110, render: (v: string | null) => v ?? '—' },
    {
      title: '操作',
      key: 'op',
      width: 220,
      render: (_, r) => (
        <Space size={4}>
          <Button size="small" type="primary" disabled={r.latest_nav === null} onClick={() => openTrade(r, 'SUBSCRIBE')}>
            申购
          </Button>
          <Button size="small" disabled={r.latest_nav === null} onClick={() => openTrade(r, 'REDEEM')}>
            赎回
          </Button>
          <Button size="small" onClick={() => void openNav(r)}>
            走势
          </Button>
        </Space>
      ),
    },
  ];

  const positionColumns: TableProps<FundPositionItem>['columns'] = [
    { title: '代码', dataIndex: 'fund_code', width: 90 },
    { title: '名称', dataIndex: 'fund_name' },
    { title: '份额', dataIndex: 'units', width: 120 },
    { title: '成本净值', dataIndex: 'avg_cost', width: 110 },
    {
      title: '最新净值',
      dataIndex: 'latest_nav',
      width: 110,
      render: (v: string | null) => v ?? '—',
    },
    {
      title: '市值',
      dataIndex: 'market_value',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} />),
    },
    {
      title: '浮动收益',
      dataIndex: 'floating_income',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} />),
    },
    {
      title: '状态',
      dataIndex: 'status',
      width: 90,
      render: (v: string) => (v === 'HOLDING' ? <StatusTag status="ACTIVE" /> : <StatusTag status="CLOSED" />),
    },
  ];

  const orderColumns: TableProps<FundOrderItem>['columns'] = [
    { title: '订单号', dataIndex: 'order_no', width: 170 },
    { title: '基金', dataIndex: 'fund_name', width: 160 },
    {
      title: '方向',
      dataIndex: 'direction',
      width: 80,
      render: (v: string) => (v === 'SUBSCRIBE' ? '申购' : '赎回'),
    },
    {
      title: '金额',
      dataIndex: 'amount',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} />),
    },
    { title: '份额', dataIndex: 'units', width: 120, render: (v: string | null) => v ?? '—' },
    { title: '成交净值', dataIndex: 'nav_snapshot', width: 110 },
    {
      title: '已实现收益',
      dataIndex: 'realized_income',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} />),
    },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          基金
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          T+0 模拟即时确认；净值快照历史不变；移动加权平均成本；浮动/已实现收益分列。
        </Typography.Paragraph>
      </div>
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'funds',
            label: '基金列表',
            children: (
              <PageState loading={loading} error={error} empty={funds.length === 0} onRetry={load}>
                <Table<FundItem>
                  rowKey="fund_code"
                  columns={fundColumns}
                  dataSource={funds}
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
              <QueryTableShell<FundPositionItem>
                rowKey="fund_code"
                columns={positionColumns}
                query={posQuery}
                filterKey={posStatus ?? ''}
                emptyText="暂无基金持仓"
                filters={
                  <Select
                    style={{ width: 140 }}
                    allowClear
                    placeholder="全部状态"
                    value={posStatus}
                    onChange={setPosStatus}
                    options={[
                      { value: 'HOLDING', label: '持有中' },
                      { value: 'CLOSED', label: '已清仓' },
                    ]}
                  />
                }
              />
            ),
          },
          {
            key: 'orders',
            label: '交易订单',
            children: (
              <QueryTableShell<FundOrderItem>
                rowKey="public_id"
                columns={orderColumns}
                query={orderQuery}
                filterKey={orderDir ?? ''}
                emptyText="暂无基金订单"
                filters={
                  <Select
                    style={{ width: 130 }}
                    allowClear
                    placeholder="全部方向"
                    value={orderDir}
                    onChange={setOrderDir}
                    options={[
                      { value: 'SUBSCRIBE', label: '申购' },
                      { value: 'REDEEM', label: '赎回' },
                    ]}
                  />
                }
              />
            ),
          },
        ]}
      />

      <Modal
        title={`${tradeFor?.direction === 'SUBSCRIBE' ? '申购' : '赎回'}「${tradeFor?.fund.fund_name ?? ''}」`}
        open={tradeFor !== null}
        onCancel={() => setTradeFor(null)}
        onOk={submitTrade}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="账户（CNY）" required>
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
          {tradeFor?.direction === 'SUBSCRIBE' ? (
            <Form.Item label="申购金额（首购 ≥1000，追加 ≥1，单笔 ≤100 万）" required>
              <Input value={amount} placeholder="0.00" suffix="CNY" onChange={(e) => setAmount(e.target.value.trim())} />
            </Form.Item>
          ) : (
            <Form.Item label="赎回份额（最小 0.0001）" required>
              <Input value={units} placeholder="0.0000" suffix="份" onChange={(e) => setUnits(e.target.value.trim())} />
            </Form.Item>
          )}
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
        title={`净值走势 ${navFor?.fund_name ?? ''}（近 90 交易日）`}
        open={navFor !== null}
        onCancel={() => setNavFor(null)}
        footer={<Button onClick={() => setNavFor(null)}>关闭</Button>}
        width={560}
        destroyOnHidden
      >
        <PageState loading={navLoading} empty={navList.length === 0} emptyText="暂无净值数据">
          <Table<{ nav_date: string; unit_nav: string }>
            rowKey="nav_date"
            columns={[
              { title: '日期', dataIndex: 'nav_date' },
              { title: '单位净值', dataIndex: 'unit_nav' },
            ]}
            dataSource={[...navList].reverse()}
            size="small"
            pagination={{ pageSize: 10, showSizeChanger: false }}
            scroll={{ y: 360 }}
          />
        </PageState>
      </Modal>
    </Space>
  );
}