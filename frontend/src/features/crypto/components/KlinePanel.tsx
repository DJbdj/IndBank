import { useCallback, useEffect, useState } from 'react';
import { Alert, Card, Empty, Select, Space, Spin, Typography } from 'antd';
import MiniChart from '@/features/statistics/components/MiniChart';
import { cryptoApi } from '@/features/crypto/api';
import { BizError } from '@/services/http';
import type { KlineItem } from '@/types/api';
import type { EChartsOption } from 'echarts';

const INTERVALS = [
  { value: 1, label: '1 分钟' },
  { value: 5, label: '5 分钟' },
  { value: 60, label: '1 小时' },
  { value: 1440, label: '1 日' },
];

/**
 * CP11 K线面板：Windows 侧 OKX 采集写入 crypto_kline，后端只读。
 * UTC 桶口径（OKX 1Dutc 日桶对齐）；行情可视化非交易依据——
 * 成交仍用 crypto_price 快照。涨红跌绿（国内惯例）。
 */
export default function KlinePanel({ assets }: { assets: string[] }) {
  const [asset, setAsset] = useState<string>(assets[0] ?? 'BTC');
  const [interval, setInterval] = useState(60);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [list, setList] = useState<KlineItem[]>([]);
  const [quote, setQuote] = useState('USDT');

  const load = useCallback(async () => {
    if (!asset) return;
    setLoading(true);
    setError(null);
    try {
      const r = await cryptoApi.klines({ asset, interval, limit: 200 });
      setList(r.list);
      setQuote(r.quote_currency);
    } catch (e) {
      setError(e instanceof BizError ? e.message : 'K线加载失败');
      setList([]);
    } finally {
      setLoading(false);
    }
  }, [asset, interval]);

  useEffect(() => {
    void load();
  }, [load]);

  useEffect(() => {
    if (assets.length && !assets.includes(asset)) setAsset(assets[0]);
  }, [assets, asset]);

  // echarts candlestick data 顺序：[open, close, low, high]
  const option: EChartsOption = {
    tooltip: { trigger: 'axis', axisPointer: { type: 'cross' } },
    grid: { left: 60, right: 20, top: 30, bottom: 60 },
    xAxis: {
      type: 'category',
      data: list.map((k) => k.bucket_ts.slice(5, 16)),
      axisLabel: { fontSize: 10 },
    },
    yAxis: {
      type: 'value',
      scale: true,
      axisLabel: { fontSize: 10 },
      splitLine: { lineStyle: { color: 'rgba(14, 15, 12, 0.08)', type: 'dashed' } },
    },
    dataZoom: [{ type: 'inside' }, { type: 'slider', height: 18, bottom: 10 }],
    series: [
      {
        type: 'candlestick',
        name: `${asset}/${quote}`,
        data: list.map((k) => [Number(k.open), Number(k.close), Number(k.low), Number(k.high)]),
        itemStyle: {
          color: '#d03238',
          color0: '#008026',
          borderColor: '#d03238',
          borderColor0: '#008026',
        },
      },
    ],
  };

  return (
    <Card
      size="small"
      title="K线走势（UTC 时间桶）"
      extra={
        <Space size={8}>
          <Select
            size="small"
            style={{ width: 90 }}
            value={asset}
            onChange={setAsset}
            options={assets.map((a) => ({ value: a, label: a }))}
          />
          <Select
            size="small"
            style={{ width: 100 }}
            value={interval}
            onChange={setInterval}
            options={INTERVALS}
          />
        </Space>
      }
    >
      {loading ? (
        <Spin description="加载K线…" />
      ) : error ? (
        <Alert type="error" showIcon title={error} />
      ) : list.length === 0 ? (
        <Empty description="暂无K线数据：请在 Windows 侧运行 scripts/win/crypto-kline-collector.py 采集（OKX 源，Kali 运行环境外源不可达）" />
      ) : (
        <Space orientation="vertical" size={4} style={{ width: '100%' }}>
          <MiniChart option={option} height={320} />
          <Typography.Text type="secondary" style={{ fontSize: 12 }}>
            数据来源 OKX（{quote} 计价）；K线为行情可视化，成交仍按系统价格快照。
          </Typography.Text>
        </Space>
      )}
    </Card>
  );
}