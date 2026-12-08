import { useCallback, useEffect, useState } from 'react';
import {
  App,
  Button,
  Card,
  Descriptions,
  Form,
  Input,
  Modal,
  Select,
  Space,
  Statistic,
  Table,
  Tabs,
  Typography,
} from 'antd';
import { LockOutlined, RetweetOutlined } from '@ant-design/icons';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { creditCardsApi } from '@/features/credit-cards/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type {
  AccountItem,
  BillItemRow,
  CardProductItem,
  CreditCardApplicationItem,
  CreditCardBillItem,
  CreditCardItem,
} from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;

/**
 * 信用卡闭环（FR-CARD，CP4/C3）：申请（B5 审核）→ 概览 → 账单/明细 → 还款。
 * 出账由管理端批处理 CREDIT_BILL 触发（每月账单日）；还款支持部分/全额并恢复额度。
 */
export default function CreditCardPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [tab, setTab] = useState('cards');
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [cards, setCards] = useState<CreditCardItem[]>([]);
  const [applications, setApplications] = useState<CreditCardApplicationItem[]>([]);
  const [products, setProducts] = useState<CardProductItem[]>([]);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);

  // 申请表单
  const [applyOpen, setApplyOpen] = useState(false);
  const [productId, setProductId] = useState<string>();
  const [occupation, setOccupation] = useState('');
  const [annualIncome, setAnnualIncome] = useState('');
  const [acting, setActing] = useState(false);

  // 账单
  const [billStatus, setBillStatus] = useState<string | undefined>();
  const [refreshKey, setRefreshKey] = useState(0);
  const [itemsFor, setItemsFor] = useState<CreditCardBillItem | null>(null);

  // 还款
  const [repayFor, setRepayFor] = useState<CreditCardBillItem | null>(null);
  const [accountId, setAccountId] = useState<string>();
  const [amount, setAmount] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [flipped, setFlipped] = useState<Record<string, boolean>>({});

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const [cc, ps, acc] = await Promise.all([
        creditCardsApi.myCards(),
        creditCardsApi.products(),
        accountsApi.list({ page: 1, size: 100 }),
      ]);
      setCards(cc.cards);
      setApplications(cc.applications);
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

  const billQuery = useCallback(
    (p: { page: number; size: number }) => creditCardsApi.bills({ ...p, status: billStatus }),
    [billStatus, refreshKey],
  );

  const itemsQuery = useCallback(
    (p: { page: number; size: number }) =>
      itemsFor
        ? creditCardsApi.billItems(itemsFor.public_id, p)
        : Promise.resolve({ list: [] as BillItemRow[], total: 0, page: 1, size: 20 }),
    [itemsFor],
  );

  const submitApply = async () => {
    if (!productId) return message.warning('请选择卡产品');
    if (!occupation.trim()) return message.warning('请填写职业');
    if (!AMOUNT_RE.test(annualIncome)) return message.warning('年收入须为非负数字，最多两位小数');
    setActing(true);
    try {
      const r = await creditCardsApi.apply({
        card_product_id: productId,
        occupation: occupation.trim(),
        annual_income: annualIncome,
      });
      message.success(`申请已提交：${r.application_no}，等待管理员审核`);
      setApplyOpen(false);
      void load();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '申请失败，请稍后重试');
    } finally {
      setActing(false);
    }
  };

  const openRepay = (b: CreditCardBillItem) => {
    setRepayFor(b);
    setAccountId(undefined);
    setAmount(b.unpaid_amount);
    setTradePwd('');
  };

  const submitRepay = () => {
    if (!repayFor) return;
    if (!accountId) return message.warning('请选择扣款账户');
    if (!AMOUNT_RE.test(amount) || /^0(\.0{1,2})?$/.test(amount))
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    const acc = accounts.find((a) => a.public_id === accountId);
    confirm({
      title: '确认还款？',
      okText: '确认还款',
      content: (
        <Space orientation="vertical" size={4}>
          <span>账单：{repayFor.bill_no}（{repayFor.bill_period}，未还 {repayFor.unpaid_amount}）</span>
          <span>扣款账户：{acc?.account_no}</span>
          <span>
            还款金额：<AmountText value={amount} strong />
          </span>
          <span>还款即时恢复信用卡可用额度；不可撤销。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await creditCardsApi.repay({
            bill_id: repayFor.public_id,
            account_id: accountId,
            amount,
            trade_password: tradePwd,
          });
          message.success(`还款成功：${r.txn_no}，剩余未还 ${r.unpaid_amount}`);
          setRepayFor(null);
          setRefreshKey((k) => k + 1);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '还款失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const billColumns: TableProps<CreditCardBillItem>['columns'] = [
    { title: '账单号', dataIndex: 'bill_no', width: 160 },
    { title: '账期', dataIndex: 'bill_period', width: 90 },
    { title: '卡号', dataIndex: 'card_no_masked', width: 200 },
    {
      title: '账单金额',
      dataIndex: 'bill_amount',
      render: (v: string) => <AmountText value={v} />,
    },
    {
      title: '未还',
      dataIndex: 'unpaid_amount',
      render: (v: string) => <AmountText value={v} strong />,
    },
    { title: '到期还款日', dataIndex: 'due_date', width: 110 },
    { title: '状态', dataIndex: 'status', width: 110, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '操作',
      key: 'op',
      width: 160,
      render: (_, r) => (
        <Space size={4}>
          <Button size="small" onClick={() => setItemsFor(r)}>
            明细
          </Button>
          {r.status !== 'PAID' && (
            <Button size="small" type="primary" onClick={() => openRepay(r)}>
              还款
            </Button>
          )}
        </Space>
      ),
    },
  ];

  const appColumns: TableProps<CreditCardApplicationItem>['columns'] = [
    { title: '申请号', dataIndex: 'application_no', width: 180 },
    { title: '卡产品', dataIndex: 'product_name' },
    { title: '状态', dataIndex: 'status', width: 100, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '审批额度',
      dataIndex: 'approved_limit',
      render: (v: string | null) => (v === null ? '—' : <AmountText value={v} />),
    },
    { title: '驳回理由', dataIndex: 'reject_reason', render: (v: string) => v || '—' },
    { title: '申请时间', dataIndex: 'applied_at', width: 170, render: (v: string) => formatDateTime(v) },
  ];

  const hasActiveCard = cards.some((c) => c.status === 'ACTIVE');
  const hasPending = applications.some((a) => a.status === 'PENDING');

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="信用卡"
        description="每人限持一张正常信用卡；账单日为每月 5 日、到期还款日为每月 25 日；消费实时占用额度，还款即刻恢复。"
      />
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'cards',
            label: '我的卡',
            children: (
              <PageState loading={loading} error={error} onRetry={load}>
                <Space orientation="vertical" size={12} style={{ width: '100%' }}>
                  {!hasActiveCard && (
                    <Button
                      type="primary"
                      disabled={hasPending}
                      onClick={() => {
                        setApplyOpen(true);
                        setProductId(undefined);
                        setOccupation('');
                        setAnnualIncome('');
                      }}
                    >
                      {hasPending ? '申请审核中' : '申请信用卡'}
                    </Button>
                  )}
                  {cards.length === 0 && applications.length === 0 && (
                    <Typography.Text type="secondary">尚未持有信用卡，点击上方按钮申请。</Typography.Text>
                  )}
                  {cards.map((c) => {
                    const isFlipped = Boolean(flipped[c.public_id]);
                    const isFrozen = c.status === 'LOST' || c.status === 'FROZEN';
                    // 仅用于额度进度条可视化宽度（0~100），业务额度数值仍由后端 Decimal 字符串直出
                    const totalNum = Number(c.total_limit);
                    const usedNum = Number(c.used_limit);
                    const usedPct =
                      totalNum > 0 && Number.isFinite(usedNum)
                        ? Math.min(100, Math.max(0, Math.round((usedNum / totalNum) * 100)))
                        : 0;
                    const toggleFlip = () =>
                      setFlipped((prev) => ({ ...prev, [c.public_id]: !prev[c.public_id] }));

                    return (
                      <div key={c.public_id} className="indbank-card-scene">
                        <div className={`indbank-card-3d${isFlipped ? ' is-flipped' : ''}`}>
                          <div className={`indbank-card-face indbank-card-face-front${isFlipped ? ' is-under' : ''}`}>
                            <Card
                              size="small"
                              className={`${c.status === 'ACTIVE' ? 'indbank-credit-card' : 'indbank-credit-card indbank-card-frozen'}`}
                              title={`${c.product_name}（${c.card_no}）`}
                              extra={
                                <Space size={8}>
                                  <StatusTag status={c.status} />
                                  <Button
                                    size="small"
                                    icon={<RetweetOutlined />}
                                    onClick={toggleFlip}
                                  >
                                    翻转卡背
                                  </Button>
                                </Space>
                              }
                            >
                              {isFrozen && (
                                <div className="indbank-freeze-veil">
                                  <span className="indbank-freeze-badge">
                                    <LockOutlined />
                                    {c.status === 'LOST' ? '已挂失 · 交易锁定' : '已冻结 · 暂停消费'}
                                  </span>
                                </div>
                              )}
                              <Space orientation="vertical" size={14} style={{ width: '100%' }}>
                                <Space size={32} wrap>
                                  <Statistic
                                    title="总额度"
                                    valueRender={() => <AmountText value={c.total_limit} strong animate />}
                                  />
                                  <Statistic
                                    title="已用额度"
                                    valueRender={() => <AmountText value={c.used_limit} animate />}
                                  />
                                  <Statistic
                                    title="可用额度"
                                    valueRender={() => <AmountText value={c.available_limit} strong animate />}
                                  />
                                  <Descriptions
                                    size="small"
                                    column={1}
                                    items={[
                                      { key: 'bill', label: '账单日', children: `每月 ${c.bill_day} 日` },
                                      { key: 'due', label: '还款日', children: `每月 ${c.due_day} 日` },
                                      { key: 'issued', label: '发卡时间', children: formatDateTime(c.issued_at) },
                                    ]}
                                  />
                                </Space>
                                <div>
                                  <div
                                    style={{
                                      display: 'flex',
                                      justifyContent: 'space-between',
                                      fontSize: 12,
                                      color: 'var(--ib-ink-2)',
                                      marginBottom: 6,
                                    }}
                                  >
                                    <span>额度已使用 {usedPct}%</span>
                                    <span>账单日每月 {c.bill_day} 日 · 还款日 {c.due_day} 日</span>
                                  </div>
                                  <div className="indbank-meter">
                                    <span style={{ width: `${usedPct}%` }} />
                                  </div>
                                </div>
                              </Space>
                            </Card>
                          </div>

                          <div className="indbank-card-face indbank-card-face-back">
                            <Card
                              size="small"
                              className="indbank-credit-card"
                              style={{ height: '100%' }}
                              title="卡片背面信息 · IndBank Security"
                              extra={
                                <Button
                                  size="small"
                                  type="primary"
                                  icon={<RetweetOutlined />}
                                  onClick={toggleFlip}
                                >
                                  返回正面
                                </Button>
                              }
                            >
                              <div
                                style={{
                                  height: 28,
                                  margin: '0 -12px 14px',
                                  background: 'rgba(15, 42, 29, .08)',
                                  borderTop: '1px solid rgba(15, 42, 29, .08)',
                                  borderBottom: '1px solid rgba(15, 42, 29, .08)',
                                }}
                              />
                              <Space orientation="vertical" size={8} style={{ width: '100%' }}>
                                <div style={{ display: 'flex', justifyContent: 'space-between', flexWrap: 'wrap', gap: 12 }}>
                                  <span>卡片等级：{c.card_level}</span>
                                  <span>安全提示：本演示卡不包含真实 CVV 与线下刷卡功能</span>
                                </div>
                                <Typography.Text style={{ color: 'var(--ib-ink-2)', fontSize: 12 }}>
                                  消费交易即时扣减可用额度并记录账单明细；每月 {c.bill_day} 日批处理出账，
                                  {c.due_day} 日为到期还款日，还款成功即刻恢复可用额度。
                                </Typography.Text>
                              </Space>
                            </Card>
                          </div>
                        </div>
                      </div>
                    );
                  })}
                  {applications.length > 0 && (
                    <Table<CreditCardApplicationItem>
                      rowKey="public_id"
                      columns={appColumns}
                      dataSource={applications}
                      pagination={false}
                      size="small"
                      scroll={{ x: 'max-content' }}
                    />
                  )}
                </Space>
              </PageState>
            ),
          },
          {
            key: 'bills',
            label: '账单与还款',
            children: (
              <QueryTableShell<CreditCardBillItem>
                rowKey="public_id"
                columns={billColumns}
                query={billQuery}
                filterKey={billStatus ?? ''}
                emptyText="暂无账单（出账由管理端批量任务在账单日触发）"
                filters={
                  <Select
                    style={{ width: 150 }}
                    allowClear
                    placeholder="全部状态"
                    value={billStatus}
                    onChange={setBillStatus}
                    options={[
                      { value: 'UNPAID', label: '未还款' },
                      { value: 'PARTIALLY_PAID', label: '部分还款' },
                      { value: 'PAID', label: '已还清' },
                      { value: 'OVERDUE', label: '已逾期' },
                    ]}
                  />
                }
              />
            ),
          },
        ]}
      />

      <Modal
        title="申请信用卡"
        open={applyOpen}
        onCancel={() => setApplyOpen(false)}
        onOk={() => void submitApply()}
        okText="提交申请"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="卡产品" required>
            <Select
              placeholder="选择卡产品"
              value={productId}
              onChange={setProductId}
              options={products.map((p) => ({
                value: p.public_id,
                label: `${p.product_name}（额度 ${p.credit_limit_min}–${p.credit_limit_max}）`,
              }))}
            />
          </Form.Item>
          <Form.Item label="职业" required>
            <Input value={occupation} maxLength={32} onChange={(e) => setOccupation(e.target.value)} />
          </Form.Item>
          <Form.Item label="年收入（元）" required>
            <Input value={annualIncome} placeholder="0.00" onChange={(e) => setAnnualIncome(e.target.value.trim())} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title={`账单明细 ${itemsFor?.bill_no ?? ''}`}
        open={itemsFor !== null}
        onCancel={() => setItemsFor(null)}
        footer={<Button onClick={() => setItemsFor(null)}>关闭</Button>}
        width={680}
        destroyOnHidden
      >
        <QueryTableShell<BillItemRow>
          rowKey="txn_no"
          columns={[
            { title: '商户', dataIndex: 'merchant_name' },
            {
              title: '金额',
              dataIndex: 'amount',
              render: (v: string) => <AmountText value={v} />,
            },
            { title: '入账时间', dataIndex: 'posted_at', width: 170, render: (v: string) => formatDateTime(v) },
            { title: '交易号', dataIndex: 'txn_no', width: 210 },
          ]}
          query={itemsQuery}
          emptyText="本期无消费明细"
        />
      </Modal>

      <Modal
        title={`还款 ${repayFor?.bill_no ?? ''}（未还 ${repayFor?.unpaid_amount ?? ''}）`}
        open={repayFor !== null}
        onCancel={() => setRepayFor(null)}
        onOk={submitRepay}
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
          <Form.Item label="还款金额（支持部分还款，≤未还金额）" required>
            <Input value={amount} suffix="CNY" onChange={(e) => setAmount(e.target.value.trim())} />
          </Form.Item>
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