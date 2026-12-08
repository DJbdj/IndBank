import { useCallback, useEffect, useState } from 'react';
import { Card, Col, Row, Space, Statistic, Table, Typography } from 'antd';
import AmountText from '@/components/AmountText';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import MiniChart from '@/features/statistics/components/MiniChart';
import { statsApi } from '@/features/statistics/api';
import { TXN_LABEL } from '@/features/transfers/labels';
import { BizError } from '@/services/http';
import type { AdminStats } from '@/types/api';

/**
 * 管理端概览（CP5/B8a）：全行用户/账户/交易/待审核/信用卡/存款聚合 + 近 14 日趋势。
 */
export default function AdminDashboardPage() {
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [data, setData] = useState<AdminStats | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      setData(await statsApi.admin());
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const trendOption = {
    tooltip: { trigger: 'axis' as const },
    legend: { data: ['交易笔数', '交易金额'] },
    xAxis: { type: 'category' as const, data: data?.daily_trend.map((d) => d.date) ?? [] },
    yAxis: [
      { type: 'value' as const, name: '笔数', splitLine: { lineStyle: { color: 'rgba(14, 15, 12, 0.08)', type: 'dashed' as const } } },
      { type: 'value' as const, name: '金额', splitLine: { show: false } },
    ],
    series: [
      {
        name: '交易笔数',
        type: 'bar' as const,
        itemStyle: { color: '#2ead4b', borderRadius: [6, 6, 0, 0] },
        data: data?.daily_trend.map((d) => d.count) ?? [],
      },
      {
        name: '交易金额',
        type: 'line' as const,
        yAxisIndex: 1,
        smooth: true,
        lineStyle: { color: '#163300', width: 2.4 },
        itemStyle: { color: '#9fe870', borderColor: '#163300', borderWidth: 2 },
        data: data?.daily_trend.map((d) => Number(d.total)) ?? [],
      },
    ],
  };

  const cards: { title: string; value: number | string; isAmount?: boolean }[] = data
    ? [
        { title: '用户总数', value: data.users_total },
        { title: '活跃用户', value: data.users_active },
        { title: '账户总数', value: data.accounts_total },
        { title: '正常账户', value: data.accounts_active },
        { title: '交易总笔数', value: data.txn_total },
        { title: '今日交易', value: data.txn_today },
        { title: '今日交易额', value: data.txn_today_amount, isAmount: true },
        { title: '待审核', value: data.pending_approvals },
        { title: '信用卡（正常/总）', value: `${data.credit_cards_active}/${data.credit_cards_total}` },
        { title: '存续定期合同', value: data.deposit_active_count },
        { title: '定期存续本金', value: data.deposit_active_principal, isAmount: true },
      ]
    : [];

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader title="概览" description="全行业务聚合统计（不含客户敏感明细）。" />
      <PageState loading={loading} error={error} onRetry={load}>
        <Space orientation="vertical" size={12} style={{ width: '100%' }}>
          <Row gutter={[12, 12]} className="indbank-kpi-grid">
            {cards.map((c) => (
              <Col xs={12} md={8} lg={6} key={c.title}>
                <Card size="small">
                  <Statistic
                    title={c.title}
                    valueRender={() =>
                      c.isAmount ? (
                        <span style={{ fontSize: 22, fontWeight: 700 }}>
                          <AmountText value={String(c.value)} strong animate />
                        </span>
                      ) : (
                        <Typography.Text strong style={{ fontSize: 22, fontFamily: 'var(--ib-font-num)' }}>
                          {c.value}
                        </Typography.Text>
                      )
                    }
                  />
                </Card>
              </Col>
            ))}
          </Row>
          <Card size="small" title="近 14 日交易趋势">
            {data && data.daily_trend.length > 0 ? (
              <MiniChart option={trendOption} />
            ) : (
              <Typography.Text type="secondary">暂无交易</Typography.Text>
            )}
          </Card>
          <Card size="small" title="按交易类型汇总（成功交易）">
            <Table
              rowKey="txn_type"
              size="small"
              pagination={false}
              dataSource={data?.by_type ?? []}
              columns={[
                { title: '类型', dataIndex: 'txn_type', render: (v: string) => TXN_LABEL[v] ?? v },
                { title: '笔数', dataIndex: 'count', width: 100 },
                {
                  title: '金额合计（原币种混计，仅演示）',
                  dataIndex: 'total',
                  render: (v: string) => <AmountText value={v} />,
                },
              ]}
            />
          </Card>
        </Space>
      </PageState>
    </Space>
  );
}