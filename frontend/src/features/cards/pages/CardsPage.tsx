import { useCallback, useEffect, useRef, useState } from 'react';
import { App, Button, Card, Col, Input, Modal, Row, Space, Table, Typography } from 'antd';
import { EyeInvisibleOutlined, EyeOutlined, LockOutlined, RetweetOutlined } from '@ant-design/icons';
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
 * 我的借记卡（FR-ACCT-06/07，对齐 Wise 标志性亮青柠 Eco 借记卡视觉）：
 * 挂失即时生效（二次确认）；解挂走审核申请。
 * 挂失后禁止转出/消费/购买，允许转入/还款（BR-ACC-03）。
 */
export default function CardsPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [list, setList] = useState<CardItem[] | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [flipped, setFlipped] = useState<Record<string, boolean>>({});
  const [revealed, setRevealed] = useState<Record<string, { card_no: string; account_no: string }>>({});
  const [revealTarget, setRevealTarget] = useState<CardItem | null>(null);
  const [tradePwd, setTradePwd] = useState('');
  const [revealing, setRevealing] = useState(false);
  const hideTimers = useRef<Record<string, ReturnType<typeof setTimeout>>>({});

  useEffect(() => {
    const timers = hideTimers.current;
    return () => {
      Object.values(timers).forEach((t) => clearTimeout(t));
    };
  }, []);

  const hideCard = (publicId: string) => {
    if (hideTimers.current[publicId]) {
      clearTimeout(hideTimers.current[publicId]);
      delete hideTimers.current[publicId];
    }
    setRevealed((prev) => {
      const next = { ...prev };
      delete next[publicId];
      return next;
    });
  };

  const openRevealModal = (c: CardItem) => {
    setRevealTarget(c);
    setTradePwd('');
  };

  const submitReveal = async () => {
    if (!revealTarget) return;
    if (!/^\d{6}$/.test(tradePwd)) {
      message.warning('请输入 6 位数字交易密码');
      return;
    }
    setRevealing(true);
    try {
      const res = await cardsApi.reveal(revealTarget.public_id, tradePwd);
      const id = revealTarget.public_id;
      setRevealed((prev) => ({ ...prev, [id]: { card_no: res.card_no, account_no: res.account_no } }));
      if (hideTimers.current[id]) clearTimeout(hideTimers.current[id]);
      hideTimers.current[id] = setTimeout(() => hideCard(id), 60_000);
      setRevealTarget(null);
      setTradePwd('');
      message.success('验证通过，完整卡号与账号将在 60 秒后自动隐藏');
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '验证失败，请稍后重试');
    } finally {
      setRevealing(false);
    }
  };

  const formatCardNumber = (no: string) => no.replace(/(\d{4})(?=\d)/g, '$1 ');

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
    {
      title: '卡号',
      dataIndex: 'card_no',
      width: 260,
      render: (v: string, c) => {
        const full = revealed[c.public_id]?.card_no;
        return full ? (
          <Typography.Text code copyable={{ text: full }}>
            {formatCardNumber(full)}
          </Typography.Text>
        ) : (
          <Typography.Text code>{v}</Typography.Text>
        );
      },
    },
    { title: '状态', dataIndex: 'status', width: 96, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '关联账户',
      dataIndex: 'account_no',
      width: 220,
      render: (v: string, c) => {
        const full = revealed[c.public_id]?.account_no;
        return full ? (
          <Typography.Text code copyable={{ text: full }}>
            {full}
          </Typography.Text>
        ) : (
          <span>{v}</span>
        );
      },
    },
    { title: '币种', dataIndex: 'currency_code', width: 100, render: (v: string) => <CurrencyBadge code={v} size={18} /> },
    { title: '账户状态', dataIndex: 'account_status', width: 96, render: (v: string) => <StatusTag status={v} /> },
    { title: '发卡时间', dataIndex: 'issued_at', width: 170, render: (v: string) => formatDateTime(v) },
    {
      title: '操作',
      key: 'op',
      width: 210,
      render: (_, c) => {
        const isShown = Boolean(revealed[c.public_id]);
        return (
          <Space size={6}>
            {isShown ? (
              <Button size="small" icon={<EyeInvisibleOutlined />} onClick={() => hideCard(c.public_id)}>
                隐藏
              </Button>
            ) : (
              <Button size="small" icon={<EyeOutlined />} onClick={() => openRevealModal(c)}>
                查看卡号
              </Button>
            )}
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
        );
      },
    },
  ];

  return (
    <Space orientation="vertical" size={22} style={{ width: '100%' }}>
      <PageHeader
        title="我的借记卡"
        description="卡号默认脱敏展示，查看完整卡号需验证交易密码；挂失即时生效并冻结转出，解挂由后台审核恢复。"
      />
      <PageState loading={loading} error={error} empty={list !== null && list.length === 0} emptyText="暂无借记卡（开户审核通过后自动发卡）" onRetry={() => void load()}>
        <Space orientation="vertical" size={22} style={{ width: '100%' }}>
          {list && list.length > 0 && (
            <Row gutter={[18, 18]}>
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
                            className={`indbank-debit-card${isFrozen ? ' indbank-card-frozen' : ''}`}
                            title={
                              <Space size={8}>
                                <span style={{ fontWeight: 800, letterSpacing: '-.02em' }}>IndBank Debit</span>
                                <CurrencyBadge code={c.currency_code} size={20} />
                              </Space>
                            }
                            extra={
                              <Space size={6}>
                                <StatusTag status={c.status} />
                                <Button
                                  size="small"
                                  icon={revealed[c.public_id] ? <EyeInvisibleOutlined /> : <EyeOutlined />}
                                  aria-label={revealed[c.public_id] ? `隐藏卡号 ${c.card_no}` : `查看完整卡号 ${c.card_no}`}
                                  onClick={() => (revealed[c.public_id] ? hideCard(c.public_id) : openRevealModal(c))}
                                />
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
                            <Space orientation="vertical" size={14} style={{ width: '100%' }}>
                              <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between' }}>
                                <div
                                  style={{
                                    width: 38,
                                    height: 26,
                                    borderRadius: 6,
                                    background: 'linear-gradient(135deg, #f3f7e8 0%, #d4e3be 100%)',
                                    border: '1px solid rgba(22, 51, 0, .24)',
                                  }}
                                />
                                <svg width="22" height="22" viewBox="0 0 24 24" fill="none" aria-hidden="true" style={{ opacity: 0.65 }}>
                                  <path d="M7.5 9.2a4.2 4.2 0 0 1 0 5.6M10.8 6.8a7.8 7.8 0 0 1 0 10.4M14.2 4.5a11.4 11.4 0 0 1 0 15" stroke="#163300" strokeWidth="1.9" strokeLinecap="round" />
                                </svg>
                              </div>
                              <div
                                style={{
                                  fontFamily: 'var(--ib-font-mono)',
                                  fontSize: 16,
                                  fontWeight: 700,
                                  letterSpacing: '0.06em',
                                  color: 'var(--ib-forest)',
                                }}
                              >
                                {revealed[c.public_id] ? (
                                  <Typography.Text
                                    copyable={{ text: revealed[c.public_id].card_no }}
                                    style={{
                                      fontFamily: 'var(--ib-font-mono)',
                                      fontSize: 16,
                                      fontWeight: 700,
                                      letterSpacing: '0.06em',
                                      color: 'var(--ib-forest)',
                                    }}
                                  >
                                    {formatCardNumber(revealed[c.public_id].card_no)}
                                  </Typography.Text>
                                ) : (
                                  c.card_no
                                )}
                              </div>
                              <div style={{ display: 'flex', justifyContent: 'space-between', fontSize: 12, color: 'rgba(22, 51, 0, 0.72)', fontWeight: 500 }}>
                                <span>
                                  关联账户：
                                  {revealed[c.public_id] ? (
                                    <Typography.Text
                                      copyable={{ text: revealed[c.public_id].account_no }}
                                      style={{ fontSize: 12, color: 'var(--ib-forest)', fontWeight: 600 }}
                                    >
                                      {revealed[c.public_id].account_no}
                                    </Typography.Text>
                                  ) : (
                                    c.account_no
                                  )}
                                </span>
                                <span>{formatDateTime(c.issued_at).slice(0, 10)}</span>
                              </div>
                            </Space>
                          </Card>
                        </div>

                        <div className="indbank-card-face indbank-card-face-back">
                          <Card
                            size="small"
                            className="indbank-card-back"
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
                            <Space orientation="vertical" size={10} style={{ width: '100%' }}>
                              <Typography.Text style={{ color: 'var(--ib-ink)', fontSize: 12.5, fontWeight: 700 }}>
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
      <Modal
        open={Boolean(revealTarget)}
        title="验证交易密码查看完整卡号"
        okText="确认查看"
        cancelText="取消"
        confirmLoading={revealing}
        onOk={() => void submitReveal()}
        onCancel={() => {
          setRevealTarget(null);
          setTradePwd('');
        }}
        destroyOnHidden
      >
        <Space orientation="vertical" size={12} style={{ width: '100%' }}>
          <Typography.Text type="secondary">
            当前卡片：{revealTarget?.card_no}。验证通过后将同时展示完整卡号与关联账号，并记入安全审计日志，60 秒后自动隐藏。
          </Typography.Text>
          <Input.Password
            placeholder="请输入 6 位数字交易密码"
            maxLength={6}
            value={tradePwd}
            onChange={(e) => setTradePwd(e.target.value.replace(/\D/g, '').slice(0, 6))}
            onPressEnter={() => void submitReveal()}
            autoFocus
          />
        </Space>
      </Modal>
    </Space>
  );
}
