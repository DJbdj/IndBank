import { useCallback, useEffect, useState } from 'react';
import {
  Alert,
  App,
  Button,
  Form,
  Input,
  Radio,
  Select,
  Space,
  Table,
  Tabs,
  Typography,
} from 'antd';
import { SwapOutlined } from '@ant-design/icons';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import SuccessReceipt from '@/components/SuccessReceipt';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { fxApi } from '@/features/forex/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { AccountItem, FxOrderItem, FxOrderResult, FxQuoteResult, FxRatesResult } from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;
const FOREX_CCY = ['USD', 'EUR', 'JPY', 'GBP', 'HKD'];

/**
 * 外汇兑换（FR-FX，对齐 Wise 标志性货币转换器 + 费率竖线连接器）：
 * 左栏：24px 浮层货币转换器 + 0 手续费与中行牌价透明竖线 + 60 秒锁价倒计时 + 电子回单；
 * 右栏：鼠尾草石中行当日牌价速查板（点击任意外币行一键切换目标币种）。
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
  const [quoteLeft, setQuoteLeft] = useState(0);
  const [swapTurns, setSwapTurns] = useState(0);
  const [lastOrder, setLastOrder] = useState<FxOrderResult | null>(null);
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

  // 报价 60s 实时倒计时（仅 UX 提示，后端最终校验 TTL）
  useEffect(() => {
    if (!quote) {
      setQuoteLeft(0);
      return;
    }
    setQuoteLeft(quote.expires_in);
    const timer = setInterval(() => {
      setQuoteLeft((prev) => (prev > 0 ? prev - 1 : 0));
    }, 1000);
    return () => clearInterval(timer);
  }, [quote]);

  const orderQuery = useCallback(
    (p: { page: number; size: number }) => fxApi.orders({ ...p, direction: orderDir }),
    [orderDir, refreshKey],
  );

  const fromCcy = direction === 'BUY_FOREX' ? 'CNY' : forexCcy;
  const toCcy = direction === 'BUY_FOREX' ? forexCcy : 'CNY';
  const fromAccount = accounts.find((a) => a.currency_code === fromCcy);
  const toAccount = accounts.find((a) => a.currency_code === toCcy);
  const currentRateRow = rates?.list.find((r) => r.currency_code === forexCcy);
  const currentNormRate =
    direction === 'BUY_FOREX' ? currentRateRow?.norm_spot_sell : currentRateRow?.norm_spot_buy;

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
          setLastOrder(r);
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
    {
      title: '币种',
      dataIndex: 'currency_code',
      width: 118,
      render: (v: string, r) => (
        <Space size={6}>
          <CurrencyBadge code={v} size={20} />
          <Typography.Text type="secondary" style={{ fontSize: 12 }}>
            {r.currency_cn_name}
          </Typography.Text>
        </Space>
      ),
    },
    {
      title: '现汇买入价',
      dataIndex: 'spot_buy',
      align: 'right',
      render: (v: string | null) => <span className="indbank-money">{v ?? '—'}</span>,
    },
    {
      title: '现汇卖出价',
      dataIndex: 'spot_sell',
      align: 'right',
      render: (v: string | null) => <span className="indbank-money">{v ?? '—'}</span>,
    },
    {
      title: '中行折算价',
      dataIndex: 'boc_conversion',
      align: 'right',
      render: (v: string | null) => <span className="indbank-money">{v ?? '—'}</span>,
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
      align: 'right',
      render: (_, r) => <AmountText value={r.from_amount} currency={r.from_currency} />,
    },
    {
      title: '到账',
      key: 'to',
      align: 'right',
      render: (_, r) => <AmountText value={r.to_amount} currency={r.to_currency} />,
    },
    { title: '成交汇率', dataIndex: 'rate_snapshot', width: 120, align: 'right' },
    {
      title: 'CNY 等值',
      dataIndex: 'cny_equivalent',
      align: 'right',
      render: (v: string) => <AmountText value={v} />,
    },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
  ];

  const forexOptions = FOREX_CCY.map((c) => ({
    value: c,
    label: <CurrencyBadge code={c} size={18} />,
  }));

  return (
    <Space orientation="vertical" size={22} style={{ width: '100%' }}>
      <PageHeader
        title="外汇兑换"
        description="人民币与 USD / EUR / JPY / GBP / HKD 实时结购汇；牌价源自中国银行（每 100 外币口径），购汇适用现汇卖出价、结汇适用现汇买入价，手续费为 0。"
      />
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'exchange',
            label: '兑换',
            children: (
              <PageState loading={loading} error={error} onRetry={load}>
                <Space orientation="vertical" size={18} style={{ width: '100%' }}>
                  {rates?.expired && (
                    <Alert
                      type="warning"
                      showIcon
                      title="牌价非当日发布或暂无有效批次"
                      description="仅当日发布的牌价有效；暂停生成新报价，请联系管理员采集或发布备用牌价。"
                    />
                  )}
                  <div className="indbank-work-split">
                    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
                      <div
                        className={`indbank-fx-converter${quote ? ' indbank-fx-quote-flash' : ''}`}
                        key={quote?.quote_id ?? 'idle'}
                      >
                        <Form layout="vertical">
                          <Form.Item label="兑换方向" required style={{ marginBottom: 16 }}>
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
                              buttonStyle="solid"
                            />
                          </Form.Item>

                          <div className="indbank-fx-pod">
                            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: 8 }}>
                              <Typography.Text type="secondary" style={{ fontSize: 12.5, fontWeight: 600 }}>
                                转出金额（{fromCcy}）
                              </Typography.Text>
                              {fromAccount ? (
                                <Typography.Text type="secondary" style={{ fontSize: 12 }}>
                                  可用 <span className="indbank-money">{fromAccount.available_amount}</span> {fromCcy}
                                </Typography.Text>
                              ) : null}
                            </div>
                            <div style={{ display: 'flex', gap: 12, alignItems: 'center' }}>
                              <Input
                                value={amount}
                                placeholder="0.00"
                                size="large"
                                variant="borderless"
                                style={{
                                  fontWeight: 800,
                                  fontSize: 24,
                                  paddingInline: 0,
                                  fontFamily: 'var(--ib-font-num)',
                                  color: 'var(--ib-ink)',
                                }}
                                onChange={(e) => {
                                  setAmount(e.target.value.trim());
                                  setQuote(null);
                                }}
                              />
                              {direction === 'BUY_FOREX' ? (
                                <span className="indbank-fx-pill">
                                  <CurrencyBadge code="CNY" size={20} />
                                </span>
                              ) : (
                                <Select
                                  value={forexCcy}
                                  aria-label="转出外币"
                                  onChange={(v) => {
                                    setForexCcy(v);
                                    setQuote(null);
                                  }}
                                  options={forexOptions}
                                  style={{ width: 126 }}
                                />
                              )}
                            </div>
                          </div>

                          <div className="indbank-fx-connector">
                            <div className="indbank-fx-connector-row">
                              <span className="indbank-fx-connector-dot" aria-hidden="true">−</span>
                              <span>
                                <strong style={{ color: 'var(--ib-forest)' }}>0.00 {fromCcy}</strong> · 透明零手续费
                              </span>
                              <button
                                type="button"
                                className="indbank-fx-swap-btn"
                                aria-label="切换购汇或结汇方向"
                                style={{ transform: `rotate(${swapTurns * 180}deg)` }}
                                onClick={() => {
                                  setDirection((d) => (d === 'BUY_FOREX' ? 'SELL_FOREX' : 'BUY_FOREX'));
                                  setSwapTurns((t) => t + 1);
                                  setQuote(null);
                                }}
                              >
                                <SwapOutlined style={{ transform: 'rotate(90deg)' }} />
                              </button>
                            </div>
                            <div className="indbank-fx-connector-row">
                              <span className="indbank-fx-connector-dot" aria-hidden="true">×</span>
                              <span>
                                {direction === 'BUY_FOREX' ? '参考汇率（现汇卖出价）' : '参考汇率（现汇买入价）'}：
                                <strong className="indbank-money" style={{ color: 'var(--ib-forest)' }}>
                                  {quote
                                    ? `1 ${forexCcy} = ${quote.rate} CNY`
                                    : currentNormRate
                                      ? `1 ${forexCcy} = ${currentNormRate} CNY`
                                      : '以实时锁价为准'}
                                </strong>
                              </span>
                            </div>
                          </div>

                          <div className="indbank-fx-pod" style={{ marginBottom: 18 }}>
                            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', marginBottom: 8 }}>
                              <Typography.Text type="secondary" style={{ fontSize: 12.5, fontWeight: 600 }}>
                                {direction === 'BUY_FOREX' ? '目标外币（预计到账）' : '目标人民币（预计到账）'}
                              </Typography.Text>
                              {toAccount ? (
                                <Typography.Text type="secondary" style={{ fontSize: 12 }}>
                                  可用 <span className="indbank-money">{toAccount.available_amount}</span> {toCcy}
                                </Typography.Text>
                              ) : null}
                            </div>
                            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center', gap: 12 }}>
                              <div style={{ fontSize: 24, fontWeight: 800, fontFamily: 'var(--ib-font-num)', color: 'var(--ib-forest)' }}>
                                {quote ? (
                                  <AmountText value={quote.to_amount_estimated} currency={quote.to_currency} strong animate />
                                ) : (
                                  <Typography.Text type="secondary" style={{ fontSize: 14, fontWeight: 500 }}>
                                    输入转出金额后获取实时锁定报价
                                  </Typography.Text>
                                )}
                              </div>
                              {direction === 'BUY_FOREX' ? (
                                <Select
                                  value={forexCcy}
                                  aria-label="目标外币"
                                  onChange={(v) => {
                                    setForexCcy(v);
                                    setQuote(null);
                                  }}
                                  options={forexOptions}
                                  style={{ width: 126 }}
                                />
                              ) : (
                                <span className="indbank-fx-pill">
                                  <CurrencyBadge code="CNY" size={20} />
                                </span>
                              )}
                            </div>
                          </div>

                          <Button
                            type="primary"
                            size="large"
                            block
                            loading={quoting}
                            disabled={rates?.expired || !rates?.batch}
                            onClick={() => void getQuote()}
                          >
                            获取报价（60 秒有效）
                          </Button>
                        </Form>
                      </div>

                      {!fromAccount && (
                        <Typography.Text type="secondary" style={{ fontSize: 12.5 }}>
                          提示：当前无正常状态 {fromCcy} 账户，请先到「开户申请」开立对应币种账户。
                        </Typography.Text>
                      )}

                      {quote && (
                        <Alert
                          type="info"
                          showIcon
                          className="indbank-state-enter indbank-fx-quote-flash"
                          title={
                            <Space size={10} wrap>
                              <span>
                                {`报价：${quote.from_amount} ${quote.from_currency} → ${quote.to_amount_estimated} ${quote.to_currency}`}
                              </span>
                              <span
                                className={`indbank-countdown-pill${quoteLeft === 0 ? ' is-expired' : quoteLeft <= 10 ? ' is-urgent' : ''}`}
                              >
                                <b key={quoteLeft} className="is-tick">
                                  {quoteLeft}
                                </b>
                                {quoteLeft > 0 ? '秒后报价失效' : '计时结束 · 建议重刷报价'}
                              </span>
                            </Space>
                          }
                          description={
                            <Space orientation="vertical" size={10}>
                              <span>
                                汇率 {quote.rate}（{quote.rate_type === 'SPOT_SELL' ? '现汇卖出价' : '现汇买入价'}）
                                ；手续费 0；有效期 {quote.expires_in} 秒
                              </span>
                              <Space size={8} wrap>
                                <Input.Password
                                  style={{ width: 186 }}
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

                      {lastOrder && !quote && (
                        <SuccessReceipt title={`兑换成功 ${lastOrder.order_no}`} subtitle="中国银行牌价实时清算完成">
                          <Space orientation="vertical" size={2}>
                            <span>
                              成交：<AmountText value={lastOrder.from_amount} currency={lastOrder.from_currency} />
                              {' → '}
                              <AmountText value={lastOrder.to_amount} currency={lastOrder.to_currency} strong />
                            </span>
                            <span>成交汇率：{lastOrder.rate_snapshot}；手续费 {lastOrder.fee}</span>
                            <span>时间：{lastOrder.txn_time}</span>
                          </Space>
                        </SuccessReceipt>
                      )}
                    </Space>

                    <aside className="indbank-summary-rail" aria-label="中行当日牌价速查">
                      <div className="indbank-summary-rail-title">
                        <span>{rates?.batch?.source_name ?? '当日参考牌价'}</span>
                        {rates?.batch ? (
                          <span style={{ fontSize: 12, fontWeight: 500, color: 'var(--ib-ink-2)' }}>
                            每 {rates.batch.quote_unit} 外币
                          </span>
                        ) : null}
                      </div>
                      {rates?.batch ? (
                        <div style={{ fontSize: 12, color: 'var(--ib-ink-2)', marginBottom: 12 }}>
                          发布时间：{rates.batch.published_at} · 点击币种行一键切换左侧转换器
                        </div>
                      ) : null}
                      <div style={{ background: '#ffffff', borderRadius: 12, overflow: 'hidden', border: '1px solid var(--ib-line-soft)' }}>
                        <Table
                          rowKey="currency_code"
                          columns={rateColumns}
                          dataSource={rates?.list ?? []}
                          pagination={false}
                          size="small"
                          scroll={{ x: 'max-content' }}
                          rowClassName={(r) =>
                            `indbank-fx-rate-row${r.currency_code === forexCcy ? ' is-active' : ''}`
                          }
                          onRow={(r) => ({
                            onClick: () => {
                              if (FOREX_CCY.includes(r.currency_code)) {
                                setForexCcy(r.currency_code);
                                setQuote(null);
                              }
                            },
                          })}
                        />
                      </div>
                    </aside>
                  </div>
                </Space>
              </PageState>
            ),
          },
          {
            key: 'orders',
            label: '兑换记录',
            children: (
              <QueryTableShell<FxOrderItem>
                surface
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
