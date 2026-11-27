import { useCallback, useEffect, useState } from 'react';
import { Button, Card, Col, DatePicker, Row, Space, Statistic, Table, Tabs, Typography } from 'antd';
import type { Dayjs } from 'dayjs';
import AmountText from '@/components/AmountText';
import PageState from '@/components/PageState';
import MiniChart from '@/features/statistics/components/MiniChart';
import { statsApi } from '@/features/statistics/api';
import { TXN_LABEL } from '@/features/transfers/labels';
import { BizError } from '@/services/http';
import type { CreditCardStats, InvestmentStats, TransactionStats } from '@/types/api';

/**
 * 统计与查询（FR-STAT，CP5/B8a）：
 * 收支趋势折线 + 分类柱状 + 商户饼图（≥3 种展现）+ 投资收益 + 信用卡统计。
 * 图表数值轴仅可视化；金额展示走 AmountText（Decimal 字符串）。
 * dayjs 仅用于日期选择器取值（antd 依赖），不做金额运算。
 */
export default function StatisticsPage() {
  const [tab, setTab] = useState('txn');
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [txn, setTxn] = useState<TransactionStats | null>(null);
  const [invest, setInvest] = useState<InvestmentStats | null>(null);
  const [credit, setCredit] = useState<CreditCardStats | null>(null);
  const [range, setRange] = useState<[Dayjs | null, Dayjs | null] | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const params =
        range && range[0] && range[1]
          ? {
              start_date: range[0].format('YYYY-MM-DD'),
              end_date: range[1].format('YYYY-MM-DD'),
            }
          : undefined;
      const [t, i, c] = await Promise.all([
        statsApi.transactions(params),
        statsApi.investment(),
        statsApi.creditCard(),
      ]);
      setTxn(t);
      setInvest(i);
      setCredit(c);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, [range]);

  useEffect(() => {
    void load();
  }, [load]);

  const trendOption = {
    tooltip: { trigger: 'axis' as const },
    legend: { data: ['收入', '支出'] },
    xAxis: { type: 'category' as const, data: txn?.trend.map((p) => p.date) ?? [] },
    yAxis: { type: 'value' as const },
    series: [
      { name: '收入', type: 'line' as const, smooth: true, data: txn?.trend.map((p) => Number(p.income)) ?? [] },
      { name: '支出', type: 'line' as const, smooth: true, data: txn?.trend.map((p) => Number(p.expense)) ?? [] },
    ],
  };

  const typeOption = {
    tooltip: { trigger: 'axis' as const },
    xAxis: {
      type: 'category' as const,
      data: txn?.by_type.map((t) => TXN_LABEL[t.txn_type] ?? t.txn_type) ?? [],
      axisLabel: { rotate: 30 },
    },
    yAxis: { type: 'value' as const },
    series: [
      {
        name: '支出金额',
        type: 'bar' as const,
        data: txn?.by_type.map((t) => Number(t.total)) ?? [],
        itemStyle: { color: '#1a4b8c' },
      },
    ],
  };

  const merchantOption = {
    tooltip: { trigger: 'item' as const },
    legend: { orient: 'vertical' as const, left: 'left' },
    series: [
      {
        name: '商户消费',
        type: 'pie' as const,
        radius: ['35%', '65%'],
        data:
          txn?.by_merchant.map((m) => ({ name: m.merchant_name, value: Number(m.total) })) ?? [],
      },
    ],
  };

  const creditMonthly = (() => {
    const months = [...new Set(credit?.monthly.map((m) => m.month) ?? [])].sort();
    const pay = months.map((mo) =>
      Number(credit?.monthly.find((m) => m.month === mo && m.txn_type === 'CARD_PAY')?.total ?? 0),
    );
    const repay = months.map((mo) =>
      Number(credit?.monthly.find((m) => m.month === mo && m.txn_type === 'CARD_REPAY')?.total ?? 0),
    );
    return { months, pay, repay };
  })();

  const creditOption = {
    tooltip: { trigger: 'axis' as const },
    legend: { data: ['消费', '还款'] },
    xAxis: { type: 'category' as const, data: creditMonthly.months },
    yAxis: { type: 'value' as const },
    series: [
      { name: '消费', type: 'bar' as const, data: creditMonthly.pay },
      { name: '还款', type: 'bar' as const, data: creditMonthly.repay },
    ],
  };

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          统计与查询
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          收支趋势 / 分类构成 / 商户分布 / 投资收益 / 信用卡账单统计（聚合口径，CNY）。
        </Typography.Paragraph>
      </div>
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'txn',
            label: '交易统计',
            children: (
              <PageState loading={loading} error={error} onRetry={load}>
                <Space orientation="vertical" size={12} style={{ width: '100%' }}>
                  <Space size={8} wrap>
                    <DatePicker.RangePicker
                      value={range}
                      onChange={(v) => setRange(v)}
                      allowClear
                    />
                    <Button onClick={() => void load()}>查询</Button>
                    <Typography.Text type="secondary">
                      区间 {txn?.start_date} ~ {txn?.end_date}，共 {txn?.total_count} 笔成功交易
                    </Typography.Text>
                  </Space>
                  <Card size="small" title="收支趋势（折线）">
                    {txn && txn.trend.length > 0 ? (
                      <MiniChart option={trendOption} />
                    ) : (
                      <Typography.Text type="secondary">区间内无 CNY 交易</Typography.Text>
                    )}
                  </Card>
                  <Row gutter={12}>
                    <Col xs={24} lg={12}>
                      <Card size="small" title="支出分类（柱状）">
                        {txn && txn.by_type.length > 0 ? (
                          <MiniChart option={typeOption} />
                        ) : (
                          <Typography.Text type="secondary">暂无支出</Typography.Text>
                        )}
                      </Card>
                    </Col>
                    <Col xs={24} lg={12}>
                      <Card size="small" title="商户消费分布（饼图）">
                        {txn && txn.by_merchant.length > 0 ? (
                          <MiniChart option={merchantOption} />
                        ) : (
                          <Typography.Text type="secondary">暂无商户消费</Typography.Text>
                        )}
                      </Card>
                    </Col>
                  </Row>
                  <Card size="small" title="分类明细">
                    <Table
                      rowKey="txn_type"
                      size="small"
                      pagination={false}
                      dataSource={txn?.by_type ?? []}
                      columns={[
                        {
                          title: '类型',
                          dataIndex: 'txn_type',
                          render: (v: string) => TXN_LABEL[v] ?? v,
                        },
                        { title: '笔数', dataIndex: 'count', width: 90 },
                        {
                          title: '金额合计',
                          dataIndex: 'total',
                          render: (v: string) => <AmountText value={v} />,
                        },
                      ]}
                    />
                  </Card>
                </Space>
              </PageState>
            ),
          },
          {
            key: 'invest',
            label: '投资收益',
            children: (
              <PageState loading={loading} error={error} onRetry={load}>
                <Row gutter={[12, 12]}>
                  <Col xs={24} md={8}>
                    <Card size="small" title="存款利息（已实现）">
                      <Statistic
                        valueRender={() => (
                          <AmountText value={invest?.deposit.realized ?? '0'} strong />
                        )}
                      />
                      <Typography.Text type="secondary">
                        {invest?.deposit.record_count ?? 0} 条结息记录
                      </Typography.Text>
                    </Card>
                  </Col>
                  <Col xs={24} md={8}>
                    <Card size="small" title="理财收益">
                      <Space orientation="vertical" size={4}>
                        <span>
                          已实现：<AmountText value={invest?.wealth.realized ?? '0'} strong />
                        </span>
                        <span>
                          浮动（持有中）：<AmountText value={invest?.wealth.floating ?? '0'} />
                        </span>
                        <span>
                          持有本金：<AmountText value={invest?.wealth.holding_principal ?? '0'} />
                        </span>
                      </Space>
                    </Card>
                  </Col>
                  <Col xs={24} md={8}>
                    <Card size="small" title="基金收益">
                      <Space orientation="vertical" size={4}>
                        <span>
                          已实现：<AmountText value={invest?.fund.realized ?? '0'} strong />
                        </span>
                        <span>
                          浮动：<AmountText value={invest?.fund.floating ?? '0'} />
                        </span>
                        <span>
                          持仓市值：<AmountText value={invest?.fund.market_value ?? '0'} />
                        </span>
                      </Space>
                    </Card>
                  </Col>
                </Row>
              </PageState>
            ),
          },
          {
            key: 'credit',
            label: '信用卡统计',
            children: (
              <PageState loading={loading} error={error} onRetry={load}>
                <Space orientation="vertical" size={12} style={{ width: '100%' }}>
                  <Row gutter={12}>
                    <Col xs={12} md={6}>
                      <Card size="small">
                        <Statistic
                          title="总额度"
                          valueRender={() => <AmountText value={credit?.total_limit ?? '0'} />}
                        />
                      </Card>
                    </Col>
                    <Col xs={12} md={6}>
                      <Card size="small">
                        <Statistic
                          title="已用额度"
                          valueRender={() => <AmountText value={credit?.used_limit ?? '0'} />}
                        />
                      </Card>
                    </Col>
                  </Row>
                  <Card size="small" title="近 12 月消费/还款（柱状）">
                    {creditMonthly.months.length > 0 ? (
                      <MiniChart option={creditOption} />
                    ) : (
                      <Typography.Text type="secondary">暂无信用卡交易</Typography.Text>
                    )}
                  </Card>
                  <Card size="small" title="账单状态汇总">
                    <Table
                      rowKey="status"
                      size="small"
                      pagination={false}
                      dataSource={credit?.bills_by_status ?? []}
                      columns={[
                        { title: '状态', dataIndex: 'status' },
                        { title: '期数', dataIndex: 'count', width: 80 },
                        {
                          title: '出账合计',
                          dataIndex: 'billed',
                          render: (v: string) => <AmountText value={v} />,
                        },
                        {
                          title: '未还合计',
                          dataIndex: 'unpaid',
                          render: (v: string) => <AmountText value={v} strong />,
                        },
                      ]}
                    />
                  </Card>
                </Space>
              </PageState>
            ),
          },
        ]}
      />
    </Space>
  );
}