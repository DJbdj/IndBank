import { useCallback, useEffect, useState } from 'react';
import { App, Button, Form, Input, Radio, Select, Space, Typography } from 'antd';
import AmountText from '@/components/AmountText';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import SuccessReceipt from '@/components/SuccessReceipt';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { creditCardsApi } from '@/features/credit-cards/api';
import { paymentsApi } from '@/features/payments/api';
import { BizError } from '@/services/http';
import type { AccountItem, CreditCardItem, MerchantItem, PaymentResult } from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;

/**
 * 商户消费（FR-TXN-03）：7:5 均衡双栏消费工作台。
 * 借记卡（PAYMENT）/ 信用卡（CARD_PAY）双通道；幂等键自动附带；金额全程字符串。
 */
export default function PaymentPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [accounts, setAccounts] = useState<AccountItem[]>([]);
  const [cards, setCards] = useState<CreditCardItem[]>([]);
  const [merchants, setMerchants] = useState<MerchantItem[]>([]);

  const [channel, setChannel] = useState<'DEBIT' | 'CREDIT'>('DEBIT');
  const [sourceId, setSourceId] = useState<string>();
  const [merchantId, setMerchantId] = useState<string>();
  const [amount, setAmount] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [remark, setRemark] = useState('');
  const [acting, setActing] = useState(false);
  const [result, setResult] = useState<PaymentResult | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const [acc, cc, ms] = await Promise.all([
        accountsApi.list({ page: 1, size: 100 }),
        creditCardsApi.myCards(),
        paymentsApi.merchants({ page: 1, size: 100 }),
      ]);
      setAccounts(acc.list.filter((a) => a.status === 'ACTIVE' && a.currency_code === 'CNY'));
      setCards(cc.cards.filter((c) => c.status === 'ACTIVE'));
      setMerchants(ms.list);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const merchant = merchants.find((m) => m.public_id === merchantId);
  const selectedAcc = channel === 'DEBIT' ? accounts.find((a) => a.public_id === sourceId) : undefined;
  const selectedCard = channel === 'CREDIT' ? cards.find((c) => c.public_id === sourceId) : undefined;
  const sourceLabel = selectedAcc?.account_no ?? selectedCard?.card_no;
  const validAmount = AMOUNT_RE.test(amount) && !/^0(\.0{1,2})?$/.test(amount);

  const submit = () => {
    if (!sourceId) return message.warning(channel === 'DEBIT' ? '请选择扣款账户' : '请选择信用卡');
    if (!merchantId) return message.warning('请选择商户');
    if (!validAmount)
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    confirm({
      title: '确认消费？',
      okText: '确认支付',
      content: (
        <Space orientation="vertical" size={4}>
          <span>商户：{merchant?.merchant_name}（{merchant?.category}）</span>
          <span>支付通道：{channel === 'DEBIT' ? '借记账户' : '信用卡'}</span>
          <span>付款方：{sourceLabel}</span>
          <span>
            金额：<AmountText value={amount} strong />
          </span>
          {remark ? <span>备注：{remark}</span> : null}
          <span>消费即时生效，成功后不可撤销（仅可冲正）。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await paymentsApi.pay({
            channel,
            source_id: sourceId,
            merchant_id: merchantId,
            amount,
            trade_password: tradePwd,
            remark: remark || undefined,
          });
          setResult(r);
          setAmount('');
          setTradePwd('');
          message.success(`消费成功：${r.txn_no}`);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '消费失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="商户消费"
        description="模拟商户消费，手续费 0；借记通道校验单笔/日累计限额，信用通道占用信用卡额度。"
      />
      <PageState loading={loading} error={error} onRetry={load}>
        <div className="indbank-work-split">
          <div className="indbank-surface-panel">
            <Form layout="vertical">
              <Form.Item label="支付通道" required>
                <Radio.Group
                  value={channel}
                  onChange={(e) => {
                    setChannel(e.target.value as 'DEBIT' | 'CREDIT');
                    setSourceId(undefined);
                  }}
                  options={[
                    { value: 'DEBIT', label: '借记账户' },
                    { value: 'CREDIT', label: '信用卡' },
                  ]}
                  optionType="button"
                  buttonStyle="solid"
                />
              </Form.Item>
              <Form.Item label={channel === 'DEBIT' ? '扣款账户（CNY）' : '选择信用卡'} required>
                <Select
                  placeholder={channel === 'DEBIT' ? '选择本人正常状态人民币账户' : '选择本人正常状态信用卡'}
                  value={sourceId}
                  onChange={setSourceId}
                  options={
                    channel === 'DEBIT'
                      ? accounts.map((a) => ({
                          value: a.public_id,
                          label: `${a.account_no}（可用 ${a.available_amount}）`,
                        }))
                      : cards.map((c) => ({
                          value: c.public_id,
                          label: `${c.card_no}（可用额度 ${c.available_limit}）`,
                        }))
                  }
                  notFoundContent={channel === 'DEBIT' ? '暂无可用人民币账户' : '暂无信用卡，请先申请'}
                />
              </Form.Item>
              <Form.Item label="商户" required>
                <Select
                  placeholder="选择模拟商户"
                  value={merchantId}
                  onChange={setMerchantId}
                  showSearch
                  optionFilterProp="label"
                  options={merchants.map((m) => ({
                    value: m.public_id,
                    label: `${m.merchant_name}（${m.category}）`,
                  }))}
                />
              </Form.Item>
              <Form.Item label="金额" required>
                <Input
                  value={amount}
                  placeholder="0.00"
                  suffix="CNY"
                  style={{ fontFamily: 'var(--ib-font-num)', fontWeight: 600 }}
                  onChange={(e) => setAmount(e.target.value.trim())}
                />
              </Form.Item>
              <Form.Item label="交易密码" required>
                <Input.Password
                  value={tradePwd}
                  maxLength={6}
                  placeholder="6 位数字"
                  onChange={(e) => setTradePwd(e.target.value.replace(/\D/g, ''))}
                />
              </Form.Item>
              <Form.Item label="备注（可选）">
                <Input value={remark} maxLength={128} onChange={(e) => setRemark(e.target.value)} />
              </Form.Item>
              <Button type="primary" size="large" loading={acting} disabled={acting} onClick={submit}>
                提交消费
              </Button>
            </Form>
          </div>

          <Space orientation="vertical" size={16} style={{ width: '100%' }}>
            <aside className="indbank-summary-rail" aria-label="实时消费核对单">
              <div className="indbank-summary-rail-title">
                <span>消费结算摘要</span>
                <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>
                  {channel === 'DEBIT' ? '借记活期扣款' : '信用额度占用'}
                </span>
              </div>
              <div className="indbank-summary-row">
                <span>付款方</span>
                <span style={{ fontFamily: 'var(--ib-font-mono)' }}>{sourceLabel ?? '未选择'}</span>
              </div>
              <div className="indbank-summary-row">
                <span>{channel === 'DEBIT' ? '账户可用余额' : '当前可用额度'}</span>
                <span>
                  {selectedAcc ? (
                    <AmountText value={selectedAcc.available_amount} />
                  ) : selectedCard ? (
                    <AmountText value={selectedCard.available_limit} />
                  ) : (
                    '—'
                  )}
                </span>
              </div>
              <div className="indbank-summary-row">
                <span>收款商户</span>
                <span>{merchant ? `${merchant.merchant_name} · ${merchant.category}` : '未选择'}</span>
              </div>
              <div className="indbank-summary-row">
                <span>支付金额</span>
                <span>{validAmount ? <AmountText value={amount} strong /> : '—'}</span>
              </div>
              <div className="indbank-summary-row">
                <span>商户手续费</span>
                <span>0.00 CNY</span>
              </div>
              <Typography.Paragraph type="secondary" style={{ fontSize: 12, margin: '12px 0 0', lineHeight: 1.6 }}>
                信用卡消费将计入当期账单并扣减可用额度；借记账户消费即时扣款并校验交易限额。
              </Typography.Paragraph>
            </aside>

            {result && (
              <SuccessReceipt title={`消费成功 ${result.txn_no}`} subtitle="商户消费实时清算完成">
                <Space orientation="vertical" size={2}>
                  <span>
                    商户：{result.merchant_name}；金额：<AmountText value={result.amount} strong />
                  </span>
                  {result.balance_after !== undefined && (
                    <span>
                      账户余额：<AmountText value={result.balance_after} />
                    </span>
                  )}
                  {result.available_limit !== undefined && (
                    <span>
                      信用卡剩余可用额度：<AmountText value={result.available_limit} />
                    </span>
                  )}
                  <span>时间：{result.txn_time}</span>
                </Space>
              </SuccessReceipt>
            )}
          </Space>
        </div>
      </PageState>
    </Space>
  );
}
