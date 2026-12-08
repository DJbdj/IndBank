import { useCallback, useEffect, useRef, useState } from 'react';
import {
  Alert,
  App,
  Button,
  Card,
  Form,
  Input,
  Modal,
  Select,
  Space,
  Table,
  Tabs,
  Tag,
  Typography,
} from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { cryptoApi } from '@/features/crypto/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type {
  AccountItem,
  CryptoNetworkItem,
  CryptoOrderItem,
  CryptoPositionItem,
  CryptoPriceItem,
  DemoWalletItem,
} from '@/types/api';
import KlinePanel from '@/features/crypto/components/KlinePanel';
import MyWalletsPanel from '@/features/crypto/components/MyWalletsPanel';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;
const QTY_RE = /^\d{1,18}(\.\d{1,8})?$/;
/** 行情自动刷新间隔（毫秒）；与每小时采集 + 60 分钟 TTL 相比足够密，页面常开也能及时看到新价 */
const PRICE_REFRESH_MS = 60_000;

/**
 * 加密货币（FR-CR，CP7/C5）：行情（USD+CNY 参考，60min TTL，CP12 起 60s 自动刷新）+ 模拟买卖 +
 * 持仓（成本/市值/已实现/浮动）+ 订单 + 演示钱包（非充值入口）。
 * 数量 8 位小数字符串；CNY 参考价=USD 价×中行折算价（可追溯 BR-CR-06）。
 */
export default function CryptoPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [tab, setTab] = useState('market');
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [prices, setPrices] = useState<CryptoPriceItem[]>([]);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);
  const [wallets, setWallets] = useState<DemoWalletItem[]>([]);
  const [disclaimer, setDisclaimer] = useState('');
  const [networks, setNetworks] = useState<CryptoNetworkItem[]>([]);

  const [tradeFor, setTradeFor] = useState<{ price: CryptoPriceItem; direction: 'BUY' | 'SELL' } | null>(null);
  const [accountId, setAccountId] = useState<string>();
  const [network, setNetwork] = useState<string>();
  const [amount, setAmount] = useState('');
  const [quantity, setQuantity] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [acting, setActing] = useState(false);

  const [posStatus, setPosStatus] = useState<string | undefined>('HOLDING');
  const [orderDir, setOrderDir] = useState<string | undefined>();
  const [refreshKey, setRefreshKey] = useState(0);
  const [priceFlash, setPriceFlash] = useState<Record<string, { dir: 'up' | 'down'; seq: number }>>({});
  const prevUsdRef = useRef<Record<string, string>>({});

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const [p, acc, w, n] = await Promise.all([
        cryptoApi.prices(),
        accountsApi.list({ page: 1, size: 100 }),
        cryptoApi.wallets(),
        cryptoApi.networks(),
      ]);
      setPrices(p.list);
      const nextMap: Record<string, string> = {};
      for (const item of p.list) nextMap[item.asset_code] = item.usd_price;
      prevUsdRef.current = nextMap;
      setAccounts(acc.list.filter((a) => a.status === 'ACTIVE' && a.currency_code === 'CNY'));
      setWallets(w.list);
      setDisclaimer(w.disclaimer);
      setNetworks(n.list);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  // 行情自动刷新：静默 refetch（不触发整页 loading，失败保留旧数据）。
  // 页面隐藏时不发请求；恢复可见立即刷一次；卸载时清 timer 与监听。
  useEffect(() => {
    let alive = true;
    const refreshPrices = async () => {
      try {
        const p = await cryptoApi.prices();
        if (!alive) return;
        const flashes: Record<string, { dir: 'up' | 'down'; seq: number }> = {};
        const nowSeq = Date.now();
        for (const item of p.list) {
          const prev = prevUsdRef.current[item.asset_code];
          if (prev && prev !== item.usd_price) {
            const diff = Number(item.usd_price) - Number(prev);
            if (diff !== 0 && Number.isFinite(diff)) {
              flashes[item.asset_code] = { dir: diff > 0 ? 'up' : 'down', seq: nowSeq };
            }
          }
          prevUsdRef.current[item.asset_code] = item.usd_price;
        }
        if (Object.keys(flashes).length > 0) setPriceFlash((old) => ({ ...old, ...flashes }));
        setPrices(p.list);
      } catch {
        // 静默：保留上次数据，下个周期重试
      }
    };
    const timer = setInterval(() => {
      if (!document.hidden) void refreshPrices();
    }, PRICE_REFRESH_MS);
    const onVisible = () => {
      if (!document.hidden) void refreshPrices();
    };
    document.addEventListener('visibilitychange', onVisible);
    return () => {
      alive = false;
      clearInterval(timer);
      document.removeEventListener('visibilitychange', onVisible);
    };
  }, []);

  const posQuery = useCallback(
    (p: { page: number; size: number }) => cryptoApi.positions({ ...p, status: posStatus }),
    [posStatus, refreshKey],
  );
  const orderQuery = useCallback(
    (p: { page: number; size: number }) => cryptoApi.orders({ ...p, direction: orderDir }),
    [orderDir, refreshKey],
  );

  const openTrade = (price: CryptoPriceItem, direction: 'BUY' | 'SELL') => {
    setTradeFor({ price, direction });
    setAccountId(undefined);
    // CP11：单链资产自动选中（BTC→Bitcoin / ETH→Ethereum）
    const chains = networks.filter((n) => n.asset_code === price.asset_code);
    setNetwork(chains.length === 1 ? chains[0].network_code : undefined);
    setAmount('');
    setQuantity('');
    setTradePwd('');
  };

  const submitTrade = () => {
    if (!tradeFor) return;
    const { price, direction } = tradeFor;
    if (!accountId) return message.warning('请选择结算账户');
    if (!network) return message.warning('请选择交易链');
    if (direction === 'BUY' && (!AMOUNT_RE.test(amount) || /^0(\.0{1,2})?$/.test(amount)))
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (direction === 'SELL' && (!QTY_RE.test(quantity) || /^0(\.0{1,8})?$/.test(quantity)))
      return message.warning('数量须为大于 0 的数字，最多八位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    const acc = accounts.find((a) => a.public_id === accountId);
    confirm({
      title: direction === 'BUY' ? '确认模拟买入？' : '确认模拟卖出？',
      okText: direction === 'BUY' ? '确认买入' : '确认卖出',
      content: (
        <Space orientation="vertical" size={4}>
          <span>资产：{price.asset_name}（{price.asset_code}）</span>
          <span>交易链：{network}</span>
          <span>CNY 参考价：{price.cny_reference_price}（USD {price.usd_price} × 中行折算价）</span>
          <span>结算账户：{acc?.account_no}</span>
          {direction === 'BUY' ? (
            <span>买入金额：<AmountText value={amount} strong />（数量按参考价折算 8 位截断）</span>
          ) : (
            <span>卖出数量：{quantity}（金额按参考价折算 2 位四舍五入）</span>
          )}
          <span>模拟交易，不涉及真实资金与链上转账；成交后不可撤销。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await cryptoApi.order({
            asset_code: price.asset_code,
            account_id: accountId,
            network,
            direction,
            amount: direction === 'BUY' ? amount : undefined,
            quantity: direction === 'SELL' ? quantity : undefined,
            trade_password: tradePwd,
          });
          message.success(
            direction === 'BUY'
              ? `买入成功：${r.order_no}，数量 ${r.quantity}`
              : `卖出成功：${r.order_no}，到账 ${r.cny_amount} 元`,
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

  const priceColumns: TableProps<CryptoPriceItem>['columns'] = [
    {
      title: '资产',
      dataIndex: 'asset_code',
      width: 112,
      render: (v: string) => <CurrencyBadge code={v} size={20} />,
    },
    { title: '名称', dataIndex: 'asset_name', width: 100 },
    {
      title: 'USD 价格',
      dataIndex: 'usd_price',
      render: (v: string, r) => {
        const f = priceFlash[r.asset_code];
        return (
          <span
            key={f ? `${r.asset_code}-${f.seq}` : r.asset_code}
            className={f ? (f.dir === 'up' ? 'indbank-price-up' : 'indbank-price-down') : undefined}
          >
            {v}
          </span>
        );
      },
    },
    {
      title: '涨跌',
      dataIndex: 'change_pct',
      width: 100,
      render: (v: string | null) => {
        if (v === null) return '—';
        const n = Number(v);
        // 国内惯例：涨红跌绿
        return (
          <Tag color={n > 0 ? 'red' : n < 0 ? 'green' : 'default'}>
            {n > 0 ? '+' : ''}{v}%
          </Tag>
        );
      },
    },
    {
      title: 'CNY 参考价',
      dataIndex: 'cny_reference_price',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} strong />),
    },
    {
      title: '换算汇率',
      dataIndex: 'usd_cny_rate',
      width: 110,
      render: (v: string | null) => v ?? '—',
    },
    { title: '来源', dataIndex: 'source', width: 100 },
    {
      title: '采集时间',
      dataIndex: 'collected_at',
      width: 230,
      render: (v: string, r) => (
        <span>
          {formatDateTime(v)}
          <Typography.Text type="secondary"> · 源 {r.source}</Typography.Text>
        </span>
      ),
    },
    {
      title: '状态',
      dataIndex: 'expired',
      width: 90,
      render: (v: boolean) => (v ? <Tag color="warning">已过期</Tag> : <Tag color="success">有效</Tag>),
    },
    {
      title: '操作',
      key: 'op',
      width: 150,
      render: (_, r) => (
        <Space size={4}>
          <Button size="small" type="primary" disabled={r.expired} onClick={() => openTrade(r, 'BUY')}>
            买入
          </Button>
          <Button size="small" disabled={r.expired} onClick={() => openTrade(r, 'SELL')}>
            卖出
          </Button>
        </Space>
      ),
    },
  ];

  const positionColumns: TableProps<CryptoPositionItem>['columns'] = [
    { title: '资产', dataIndex: 'asset_code', width: 80 },
    { title: '数量', dataIndex: 'quantity', width: 160 },
    { title: '平均成本', dataIndex: 'avg_cost', width: 130 },
    {
      title: '最新价',
      dataIndex: 'latest_price',
      width: 130,
      render: (v: string | null) => v ?? '—',
    },
    {
      title: '市值',
      dataIndex: 'market_value',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} />),
    },
    {
      title: '已实现收益',
      dataIndex: 'realized_income',
      render: (v: string) => <AmountText value={v} />,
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

  const orderColumns: TableProps<CryptoOrderItem>['columns'] = [
    { title: '订单号', dataIndex: 'order_no', width: 170 },
    { title: '资产', dataIndex: 'asset_code', width: 80 },
    { title: '链', dataIndex: 'network', width: 100 },
    {
      title: '方向',
      dataIndex: 'direction',
      width: 70,
      render: (v: string) => (v === 'BUY' ? '买入' : '卖出'),
    },
    { title: '数量', dataIndex: 'quantity', width: 160 },
    { title: '价格快照', dataIndex: 'price_snapshot', width: 130 },
    {
      title: '结算金额',
      dataIndex: 'cny_amount',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '已实现收益',
      dataIndex: 'realized_income',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} />),
    },
    { title: '状态', dataIndex: 'status', width: 80, render: (v: string) => <StatusTag status={v} /> },
    { title: '时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
  ];

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="加密货币（模拟）"
        description={
          <>
            <span className="indbank-live-dot" aria-hidden="true" />
            真实行情、模拟交易、公开地址展示；CNY 参考价 = USD 价 × 中行折算价（可追溯）；不涉及私钥与链上转账。行情来源：OKX / Binance 每小时采集（USDT≈USD 口径）/ 管理员发布；页面每 60 秒自动刷新。
          </>
        }
      />
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'market',
            label: '行情与交易',
            children: (
              <PageState loading={loading} error={error} empty={prices.length === 0} onRetry={load}>
                <Space orientation="vertical" size={16} style={{ width: '100%' }}>
                  <div className="indbank-surface-panel-tight">
                    <Table<CryptoPriceItem>
                      rowKey="asset_code"
                      columns={priceColumns}
                      dataSource={prices}
                      pagination={false}
                      size="medium"
                      scroll={{ x: 'max-content' }}
                    />
                  </div>
                  <KlinePanel assets={prices.map((p) => p.asset_code)} />
                </Space>
              </PageState>
            ),
          },
          {
            key: 'positions',
            label: '我的持仓',
            children: (
              <QueryTableShell<CryptoPositionItem>
                rowKey="asset_code"
                columns={positionColumns}
                query={posQuery}
                filterKey={posStatus ?? ''}
                emptyText="暂无加密持仓"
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
            label: '交易记录',
            children: (
              <QueryTableShell<CryptoOrderItem>
                rowKey="public_id"
                columns={orderColumns}
                query={orderQuery}
                filterKey={orderDir ?? ''}
                emptyText="暂无加密订单"
                filters={
                  <Select
                    style={{ width: 130 }}
                    allowClear
                    placeholder="全部方向"
                    value={orderDir}
                    onChange={setOrderDir}
                    options={[
                      { value: 'BUY', label: '买入' },
                      { value: 'SELL', label: '卖出' },
                    ]}
                  />
                }
              />
            ),
          },
          {
            key: 'my-wallets',
            label: '我的钱包',
            children: <MyWalletsPanel networks={networks} />,
          },
          {
            key: 'wallets',
            label: '演示钱包',
            children: (
              <PageState loading={loading} error={error} empty={wallets.length === 0} onRetry={load}>
                <Space orientation="vertical" size={12} style={{ width: '100%' }}>
                  <Alert type="warning" showIcon title="演示用途，非充值入口" description={disclaimer} />
                  {wallets.map((w) => (
                    <Card
                      key={`${w.asset_code}-${w.network}`}
                      size="small"
                      title={`${w.asset_name}（${w.network}）`}
                      extra={
                        w.explorer_url_template ? (
                          <Button
                            size="small"
                            onClick={() => {
                              const url = w.explorer_url_template.replace('{addr}', w.address);
                              Modal.confirm({
                                title: '即将离开 IndBank',
                                content: '将打开外部区块浏览器（仅查看公开地址，不调用任何私钥接口）。',
                                okText: '继续打开',
                                onOk: () => {
                                  window.open(url, '_blank', 'noopener');
                                },
                              });
                            }}
                          >
                            区块浏览器
                          </Button>
                        ) : null
                      }
                    >
                      <Space orientation="vertical" size={4}>
                        <Typography.Text code copyable={{ text: w.address }}>
                          {w.address}
                        </Typography.Text>
                        <Typography.Text type="secondary">{w.label}</Typography.Text>
                      </Space>
                    </Card>
                  ))}
                </Space>
              </PageState>
            ),
          },
        ]}
      />

      <Modal
        title={`${tradeFor?.direction === 'BUY' ? '模拟买入' : '模拟卖出'} ${tradeFor?.price.asset_name ?? ''}`}
        open={tradeFor !== null}
        onCancel={() => setTradeFor(null)}
        onOk={submitTrade}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="结算账户（CNY）" required>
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
          <Form.Item label="交易链" required>
            <Select
              placeholder="选择交易链（订单记录链信息）"
              value={network}
              onChange={setNetwork}
              options={networks
                .filter((n) => n.asset_code === tradeFor?.price.asset_code)
                .map((n) => ({ value: n.network_code, label: `${n.network_name}（${n.network_code}）` }))}
            />
          </Form.Item>
          {tradeFor?.direction === 'BUY' ? (
            <Form.Item label="买入金额（CNY）" required>
              <Input value={amount} placeholder="0.00" suffix="CNY" onChange={(e) => setAmount(e.target.value.trim())} />
            </Form.Item>
          ) : (
            <Form.Item label="卖出数量（最多 8 位小数）" required>
              <Input value={quantity} placeholder="0.00000000" onChange={(e) => setQuantity(e.target.value.trim())} />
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
    </Space>
  );
}