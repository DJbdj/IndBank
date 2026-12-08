import { useCallback, useEffect, useState } from 'react';
import { App, Button, Card, Col, Row, Space, Table, Typography } from 'antd';
import { LockOutlined, RetweetOutlined } from '@ant-design/icons';
import type { TableProps } from 'antd';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { cardsApi } from '@/features/accounts/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { CardItem } from '@/types/api';

/**
 * 我的借记卡（FR-ACCT-06/07）：挂失即时生效（二次确认）；解挂走审核申请。
 * 挂失后禁止转出/消费/购买，允许转入/还款（BR-ACC-03）。
 */
export default function CardsPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [list, setList] = useState<CardItem[] | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [flipped, setFlipped] = useState<Record<string, boolean>>({});

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const res = await cardsApi.list();
      setList(res.list);
    } catch (e) {
      setList(null);
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const doLoss = (c: CardItem) => {
    confirm({
      title: '确认挂失该卡？',
      content: (
        <Space orientation="vertical" size={4}>
          <span>卡号：{c.card_no}</span>
          <span>关联账户：{c.account_no}（{c.currency_code}）</span>
          <Typography.Text type="danger">
            挂失即时生效：账户与卡同时置为挂失，禁止转出/消费/购买；允许转入/还款。解挂需管理员审核。
          </Typography.Text>
        </Space>
      ),
      okText: '确认挂失',
      onOk: async () => {
        await cardsApi.loss(c.public_id);
        message.success('挂失已生效');
        await load();
      },
    });
  };

  const doUnloss = (c: CardItem) => {
    confirm({
      title: '提交解挂申请？',
      content: `卡号 ${c.card_no} 的解挂申请将提交管理员审核，审核通过后账户与卡恢复正常。`,
      okText: '提交申请',
      danger: false,
      onOk: async () => {
        await cardsApi.unloss(c.public_id, '卡片找回，申请解挂');
        message.success('解挂申请已提交');
        await load();
      },
    });
  };

  const columns: TableProps<CardItem>['columns'] = [
    { title: '卡号（脱敏）', dataIndex: 'card_no', width: 240, render: (v: string) => <Typography.Text code>{v}</Typography.Text> },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '关联账户', dataIndex: 'account_no', width: 200 },
    { title: '币种', dataIndex: 'currency_code', width: 96, render: (v: string) => <CurrencyBadge code={v} size={18} /> },
    { title: '账户状态', dataIndex: 'account_status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '发卡时间', dataIndex: 'issued_at', width: 170, render: (v: string) => formatDateTime(v) },
    {
      title: '操作',
      key: 'op',
      width: 140,
      render: (_, c) => (
        <Space size={4}>
          {c.status === 'ACTIVE' && (
            <Button size="small" danger onClick={() => doLoss(c)}>
              挂失
            </Button>
          )}
          {c.status === 'LOST' && (
            <Button size="small" onClick={() => doUnloss(c)}>
              解挂申请
            </Button>
          )}
        </Space>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="我的借记卡"
        description="卡号默认脱敏展示，查看完整卡号需验证交易密码；挂失即时生效并冻结转出，解挂由后台审核恢复。"
      />
      <PageState loading={loading} error={error} empty={list !== null && list.length === 0} emptyText="暂无借记卡（开户审核通过后自动发卡）" onRetry={() => void load()}>
        <Space orientation="vertical" size={18} style={{ width: '100%' }}>
          {list && list.length > 0 && (
            <Row gutter={[14, 14]}>
              {list.map((c) => {
                const isFlipped = Boolean(flipped[c.public_id]);
                const isFrozen = c.status === 'LOST' || c.status === 'FROZEN' || c.status === 'DISABLED';
                const toggleFlip = () =>
                  setFlipped((prev) => ({ ...prev, [c.public_id]: !prev[c.public_id] }));
                return (
                  <Col xs={24} md={12} xl={8} key={c.public_id}>
                    <div className="indbank-card-scene">
                      <div className={`indbank-card-3d${isFlipped ? ' is-flipped' : ''}`}>
                        <div className={`indbank-card-face indbank-card-face-front${isFlipped ? ' is-under' : ''}`}>
                          <Card
                            size="small"
                            className={`indbank-credit-card${isFrozen ? ' indbank-card-frozen' : ''}`}
                            title={
                              <Space size={8}>
                                <span style={{ fontWeight: 600 }}>IndBank Debit</span>
                                <CurrencyBadge code={c.currency_code} size={18} />
                              </Space>
                            }
                            extra={
                              <Space size={6}>
                                <StatusTag status={c.status} />
                                <Button
                                  size="small"
                                  icon={<RetweetOutlined />}
                                  aria-label={`翻转卡面 ${c.card_no}`}
                                  onClick={toggleFlip}
                                />
                              </Space>
                            }
                          >
                            {isFrozen && (
                              <div className="indbank-freeze-veil">
                                <span className="indbank-freeze-badge">
                                  <LockOutlined />
                                  {c.status === 'LOST' ? '已挂失 · 资金保护中' : '已冻结 · 暂停转出'}
                                </span>
                              </div>
                            )}
                            <Space orientation="vertical" size={10} style={{ width: '100%' }}>
                              <div
                                style={{
                                  width: 34,
                                  height: 22,
                                  borderRadius: 4,
                                  background: '#eff4e3',
                                  border: '1px solid #c5d1b4',
                                }}
                              />
                              <div
                                style={{
                                  fontFamily: 'var(--ib-font-mono)',
                                  fontSize: 15,
                                  fontWeight: 600,
                                  letterSpacing: '0.05em',
                                  color: 'var(--ib-forest)',
                                }}
                              >
                                {c.card_no}
                              </div>
                              <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: 12, color: 'var(--ib-ink-3)' }}>
                                <span>关联账户：{c.account_no}</span>
                                <span>{formatDateTime(c.issued_at).slice(0, 10)}</span>
                              </div>
                            </Space>
                          </Card>
                        </div>

                        <div className="indbank-card-face indbank-card-face-back">
                          <Card
                            size="small"
                            className="indbank-credit-card"
                            style={{ height: '100%' }}
                            title="卡片背面 · 安全规则"
                            extra={
                              <Button
                                size="small"
                                type="primary"
                                icon={<RetweetOutlined />}
                                onClick={toggleFlip}
                              >
                                正面
                              </Button>
                            }
                          >
                            <Space orientation="vertical" size={8} style={{ width: '100%' }}>
                              <Typography.Text style={{ color: 'var(--ib-ink)', fontSize: 12, fontWeight: 600 }}>
                                关联活期账户：{c.account_no}（{c.currency_code}）
                              </Typography.Text>
                              <Typography.Text style={{ color: 'var(--ib-ink-2)', fontSize: 12 }}>
                                挂失即时生效并同步锁定转出与消费；解挂须提交审核恢复。
                              </Typography.Text>
                              <div>
                                {c.status === 'ACTIVE' && (
                                  <Button size="small" danger onClick={() => doLoss(c)}>
                                    立即挂失
                                  </Button>
                                )}
                                {c.status === 'LOST' && (
                                  <Button size="small" type="primary" onClick={() => doUnloss(c)}>
                                    提交解挂申请
                                  </Button>
                                )}
                              </div>
                            </Space>
                          </Card>
                        </div>
                      </div>
                    </div>
                  </Col>
                );
              })}
            </Row>
          )}
          <div className="indbank-surface-panel-tight">
            <Table<CardItem> rowKey="public_id" columns={columns} dataSource={list ?? []} size="medium" pagination={false} scroll={{ x: 'max-content' }} />
          </div>
        </Space>
      </PageState>
    </Space>
  );
}