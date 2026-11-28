import { useCallback, useEffect, useState } from 'react';
import {
  Alert,
  App,
  Button,
  Descriptions,
  Form,
  Input,
  Radio,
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
import { fxApi } from '@/features/forex/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { AccountItem, FxOrderItem, FxQuoteResult, FxRatesResult } from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;
const FOREX_CCY = ['USD', 'EUR', 'JPY', 'GBP', 'HKD'];

/**
 * 外汇兑换（FR-FX，CP6/C4）：牌价展示（来源/时间/单位/过期标识）+
 * 报价（60s 倒计时仅 UX，后端再校验）+ 成交二次确认 + 兑换记录。
 * 购汇用现汇卖出价 / 结汇用现汇买入价（BR-FX-01）。
 */
export default function ForexPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [tab, setTab] = useState('exchange');
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [rates, setRates] = useState<FxRatesResult | null>(null);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);

  const [direction, setDirection] = useState<'BUY_FOREX' | 'SELL_FOREX'>('BUY_FOREX');
  const [forexCcy, setForexCcy] = useState<string>('USD');
  const [amount, setAmount] = useState('');
  const [quoting, setQuoting] = useState(false);
  const [quote, setQuote] = useState<FxQuoteResult | null>(null);
  const [tradePwd, setTradePwd] = useState('');
  const [acting, setActing] = useState(false);
  const [orderDir, setOrderDir] = useState<string | undefined>();
  const [refreshKey, setRefreshKey] = useState(0);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const [r, acc] = await Promise.all([fxApi.rates(), accountsApi.list({ page: 1, size: 100 })]);
      setRates(r);
      setAccounts(acc.list.filter((a) => a.status === 'ACTIVE'));
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const orderQuery = useCallback(
    (p: { page: number; size: number }) => fxApi.orders({ ...p, direction: orderDir }),
    [orderDir, refreshKey],
  );

  const fromCcy = direction === 'BUY_FOREX' ? 'CNY' : forexCcy;
  const toCcy = direction === 'BUY_FOREX' ? forexCcy : 'CNY';
  const fromAccount = accounts.find((a) => a.currency_code === fromCcy);
  const toAccount = accounts.find((a) => a.currency_code === toCcy);

  const getQuote = async () => {
    if (!AMOUNT_RE.test(amount) || /^0(\.0{1,2})?$/.test(amount))
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (!fromAccount) return message.warning(`无正常状态的 ${fromCcy} 账户，请先开户`);
    if (!toAccount) return message.warning(`无正常状态的 ${toCcy} 账户，请先开户`);
    setQuoting(true);
    setQuote(null);
    try {
      const q = await fxApi.quote({
        direction,
        from_currency: fromCcy,
        to_currency: toCcy,
        from_amount: amount,
      });
      setQuote(q);
      setTradePwd('');
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '报价失败，请稍后重试');
    } finally {
      setQuoting(false);
    }
  };

  const submitOrder = () => {
    if (!quote) return;
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    confirm({
      title: '确认兑换？',
      okText: '确认兑换',
      content: (
        <Space orientation="vertical" size={4}>
          <span>
            方向：{quote.direction === 'BUY_FOREX' ? '人民币购汇' : '外币结汇'}（
            {quote.from_currency}→{quote.to_currency}）
          </span>
          <span>
            转出：<AmountText value={quote.from_amount} currency={quote.from_currency} strong />
          </span>
          <span>
            预计到账：<AmountText value={quote.to_amount_estimated} currency={quote.to_currency} strong />
          </span>
          <span>
            成交汇率：{quote.rate}（{quote.rate_type === 'SPOT_SELL' ? '现汇卖出价' : '现汇买入价'}）；手续费 0
          </span>
          <span>报价 {quote.expires_in} 秒内有效（后端校验）；成交后不可撤销。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await fxApi.order({ quote_id: quote.quote_id, trade_password: tradePwd });
          message.success(`兑换成功：${r.order_no}，到账 ${r.to_amount} ${r.to_currency}`);
          setQuote(null);
          setAmount('');
          setRefreshKey((k) => k + 1);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '兑换失败，请稍后重试');
          setQuote(null);
        } finally {
          setActing(false);
        }
      },
    });
  };

  const rateColumns: TableProps<FxRatesResult['list'][number]>['columns'] = [
    { title: '币种', dataIndex: 'currency_code', width: 80 },
    { title: '名称', dataIndex: 'currency_cn_name', width: 80 },
    {
      title: '现汇买入价',
      dataIndex: 'spot_buy',
      render: (v: string | null) => v ?? '—',
    },
    {
      title: '现汇卖出价',
      dataIndex: 'spot_sell',
      render: (v: string | null) => v ?? '—',
    },
    {
      title: '中行折算价',
      dataIndex: 'boc_conversion',
      render: (v: string | null) => v ?? '—',
    },
  ];

  const orderColumns: TableProps<FxOrderItem>['columns'] = [
    { title: '订单号', dataIndex: 'order_no', width: 170 },
    {
      title: '方向',
      dataIndex: 'direction',
      width: 90,
      render: (v: string) => (v === 'BUY_FOREX' ? '购汇' : '结汇'),
    },
    {
      title: '转出',
      key: 'from',
      render: (_, r) => <AmountText value={r.from_amount} currency={r.from_currency} />,
    },
    {
      title: '到账',
      key: 'to',
      render: (_, r) => <AmountText value={r.to_amount} currency={r.to_currency} />,
    },
    { title: '成交汇率', dataIndex: 'rate_snapshot', width: 120 },
    {
      title: 'CNY 等值',
      dataIndex: 'cny_equivalent',
      render: (v: string) => <AmountText value={v} />,
    },
    { title: '状态', dataIndex: 'status', width: 80, render: (v: string) => <StatusTag status={v} /> },
    { title: '时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          外汇兑换
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          人民币 ↔ USD/EUR/JPY/GBP/HKD；数据来源：中国银行 www.boc.cn（每 100 外币口径）；
          购汇用现汇卖出价、结汇用现汇买入价；手续费 0。
        </Typography.Paragraph>
      </div>
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'exchange',
            label: '兑换',
            children: (
              <PageState loading={loading} error={error} onRetry={load}>
                <Space orientation="vertical" size={12} style={{ width: '100%' }}>
                  {rates?.expired && (
                    <Alert
                      type="warning"
                      showIcon
                      title="牌价非当日发布或暂无有效批次"
                      description="仅当日发布的牌价有效；暂停生成新报价，请联系管理员采集或发布备用牌价。"
                    />
                  )}
                  {rates?.batch && (
                    <Descriptions
                      size="small"
                      column={3}
                      items={[
                        { key: 'src', label: '来源', children: rates.batch.source_name },
                        { key: 'pub', label: '发布时间', children: rates.batch.published_at },
                        { key: 'unit', label: '牌价单位', children: `每 ${rates.batch.quote_unit} 外币` },
                      ]}
                    />
                  )}
                  <Table
                    rowKey="currency_code"
                    columns={rateColumns}
                    dataSource={rates?.list ?? []}
                    pagination={false}
                    size="small"
                    scroll={{ x: 'max-content' }}
                  />
                  <Form layout="vertical" style={{ maxWidth: 520 }}>
                    <Form.Item label="兑换方向" required>
                      <Radio.Group
                        value={direction}
                        onChange={(e) => {
                          setDirection(e.target.value as 'BUY_FOREX' | 'SELL_FOREX');
                          setQuote(null);
                        }}
                        options={[
                          { value: 'BUY_FOREX', label: '人民币购汇（CNY→外币）' },
                          { value: 'SELL_FOREX', label: '外币结汇（外币→CNY）' },
                        ]}
                        optionType="button"
                      />
                    </Form.Item>
                    <Form.Item label={direction === 'BUY_FOREX' ? '目标外币' : '转出外币'} required>
                      <Select
                        value={forexCcy}
                        onChange={(v) => {
                          setForexCcy(v);
                          setQuote(null);
                        }}
                        options={FOREX_CCY.map((c) => ({ value: c, label: c }))}
                        style={{ width: 160 }}
                      />
                    </Form.Item>
                    <Form.Item label={`转出金额（${fromCcy}）`} required>
                      <Input
                        value={amount}
                        placeholder="0.00"
                        suffix={fromCcy}
                        onChange={(e) => {
                          setAmount(e.target.value.trim());
                          setQuote(null);
                        }}
                      />
                    </Form.Item>
                    <Button
                      type="primary"
                      loading={quoting}
                      disabled={rates?.expired || !rates?.batch}
                      onClick={() => void getQuote()}
                    >
                      获取报价（60 秒有效）
                    </Button>
                  </Form>
                  {quote && (
                    <Alert
                      type="info"
                      showIcon
                      title={`报价：${quote.from_amount} ${quote.from_currency} → ${quote.to_amount_estimated} ${quote.to_currency}`}
                      description={
                        <Space orientation="vertical" size={4}>
                          <span>
                            汇率 {quote.rate}（{quote.rate_type === 'SPOT_SELL' ? '现汇卖出价' : '现汇买入价'}）
                            ；手续费 0；有效期 {quote.expires_in} 秒
                          </span>
                          <Space size={8}>
                            <Input.Password
                              style={{ width: 180 }}
                              value={tradePwd}
                              maxLength={6}
                              placeholder="交易密码（6 位数字）"
                              onChange={(e) => setTradePwd(e.target.value.replace(/\D/g, ''))}
                            />
                            <Button type="primary" loading={acting} onClick={submitOrder}>
                              确认兑换
                            </Button>
                          </Space>
                        </Space>
                      }
                    />
                  )}
                  {!fromAccount && (
                    <Typography.Text type="secondary">
                      提示：无正常状态 {fromCcy} 账户，请先到「开户申请」开立。
                    </Typography.Text>
                  )}
                </Space>
              </PageState>
            ),
          },
          {
            key: 'orders',
            label: '兑换记录',
            children: (
              <QueryTableShell<FxOrderItem>
                rowKey="public_id"
                columns={orderColumns}
                query={orderQuery}
                filterKey={orderDir ?? ''}
                emptyText="暂无兑换记录"
                filters={
                  <Select
                    style={{ width: 130 }}
                    allowClear
                    placeholder="全部方向"
                    value={orderDir}
                    onChange={setOrderDir}
                    options={[
                      { value: 'BUY_FOREX', label: '购汇' },
                      { value: 'SELL_FOREX', label: '结汇' },
                    ]}
                  />
                }
              />
            ),
          },
        ]}
      />
    </Space>
  );
}