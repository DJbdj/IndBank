import { useCallback, useEffect, useState } from 'react';
import { App, Button, Form, Input, Select, Space, Typography } from 'antd';
import AmountText from '@/components/AmountText';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import PageState from '@/components/PageState';
import StatusTag from '@/components/StatusTag';
import SuccessReceipt from '@/components/SuccessReceipt';
import { useConfirmAction } from '@/components/ConfirmAction';
import { accountsApi } from '@/features/accounts/api';
import { transfersApi } from '@/features/transfers/api';
import { BizError } from '@/services/http';
import type { AccountItem, RecipientInfo, TransferResult } from '@/types/api';

const AMOUNT_RE = /^\d{1,16}(\.\d{1,2})?$/;

/**
 * 转账（FR-TXN-01/02）：7:5 均衡双栏交易工作台（左侧表单 + 右侧实时核对单）。
 * 同币种本人 ACTIVE 账户 → 行内任意 ACTIVE 账户；
 * 提交前二次确认显示关键内容；幂等键由 http.ts 自动附带；金额全程字符串。
 */
export default function TransferPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [accounts, setAccounts] = useState<AccountItem[] | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const [fromId, setFromId] = useState<string>();
  const [toNo, setToNo] = useState('');
  const [amount, setAmount] = useState('');
  const [tradePwd, setTradePwd] = useState('');
  const [remark, setRemark] = useState('');
  const [recipient, setRecipient] = useState<RecipientInfo | null>(null);
  const [recipientErr, setRecipientErr] = useState<string | null>(null);
  const [acting, setActing] = useState(false);
  const [result, setResult] = useState<TransferResult | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const res = await accountsApi.list({ page: 1, size: 100 });
      setAccounts(res.list.filter((a) => a.status === 'ACTIVE'));
    } catch (e) {
      setAccounts(null);
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const from = accounts?.find((a) => a.public_id === fromId);
  const validAmount = AMOUNT_RE.test(amount) && !/^0(\.0{1,2})?$/.test(amount);

  const checkRecipient = async () => {
    setRecipient(null);
    setRecipientErr(null);
    if (!/^\d{16}$/.test(toNo)) return;
    try {
      const r = await transfersApi.validateRecipient(toNo);
      if (!r.exists) setRecipientErr('收款账户不存在');
      else if (r.status !== 'ACTIVE') setRecipientErr('收款账户非正常状态，无法入账');
      else setRecipient(r);
    } catch (e) {
      setRecipientErr(e instanceof BizError ? e.message : '收款账户校验失败');
    }
  };

  const submit = () => {
    if (!from) return message.warning('请选择转出账户');
    if (!/^\d{16}$/.test(toNo)) return message.warning('收款账号须为 16 位数字');
    if (!validAmount)
      return message.warning('金额须为大于 0 的数字，最多两位小数');
    if (!/^\d{6}$/.test(tradePwd)) return message.warning('交易密码须为 6 位数字');
    if (recipientErr) return message.warning(recipientErr);
    confirm({
      title: '确认转账？',
      okText: '确认转账',
      content: (
        <Space orientation="vertical" size={4}>
          <span>转出账户：{from.account_no}（{from.currency_code}）</span>
          <span>
            收款账户：{recipient?.account_no_masked ?? toNo}
            {recipient?.payee_name ? `（${recipient.payee_name}）` : ''}
          </span>
          <span>
            金额：<AmountText value={amount} currency={from.currency_code} strong />
          </span>
          {remark ? <span>备注：{remark}</span> : null}
          <span>转账即时生效，成功后不可撤销（仅可冲正）。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await transfersApi.transfer({
            from_account_id: from.public_id,
            to_account_no: toNo,
            amount,
            trade_password: tradePwd,
            remark: remark || undefined,
          });
          setResult(r);
          setAmount('');
          setTradePwd('');
          message.success(`转账成功：${r.txn_no}`);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '转账失败，请稍后重试');
        } finally {
          setActing(false);
        }
      },
    });
  };

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="转账"
        description="同币种实时转账；单笔与日累计限额校验；重复提交由幂等键防护。"
      />
      <PageState loading={loading} error={error} empty={accounts?.length === 0} emptyText="暂无可用账户，请先开户" onRetry={load}>
        <div className="indbank-work-split">
          <div className="indbank-surface-panel">
            <Form layout="vertical">
              <Form.Item label="转出账户" required>
                <Select
                  placeholder="选择本人正常状态账户"
                  value={fromId}
                  onChange={(v) => setFromId(v)}
                  options={(accounts ?? []).map((a) => ({
                    value: a.public_id,
                    label: `${a.account_no}（${a.currency_code} 可用 ${a.available_amount}）`,
                  }))}
                />
              </Form.Item>
              <Form.Item
                label="收款账号（16 位）"
                required
                validateStatus={recipientErr ? 'error' : undefined}
                help={recipientErr ?? (recipient ? `收款人：${recipient.payee_name}（${recipient.currency_code}）` : undefined)}
              >
                <Input
                  value={toNo}
                  maxLength={16}
                  placeholder="行内账户账号"
                  style={{ fontFamily: 'var(--ib-font-mono)' }}
                  onChange={(e) => setToNo(e.target.value.replace(/\D/g, ''))}
                  onBlur={() => void checkRecipient()}
                />
              </Form.Item>
              <Form.Item label="金额" required>
                <Input
                  value={amount}
                  placeholder="0.00"
                  suffix={from?.currency_code ?? 'CNY'}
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
                提交转账
              </Button>
            </Form>
          </div>

          <Space orientation="vertical" size={16} style={{ width: '100%' }}>
            <aside className="indbank-summary-rail" aria-label="实时转账核对单">
              <div className="indbank-summary-rail-title">
                <span>转账摘要核对</span>
                {from ? <CurrencyBadge code={from.currency_code} size={18} /> : null}
              </div>
              <div className="indbank-summary-row">
                <span>出账账户</span>
                <span style={{ fontFamily: 'var(--ib-font-mono)' }}>{from ? from.account_no : '未选择'}</span>
              </div>
              <div className="indbank-summary-row">
                <span>当前可用余额</span>
                <span>
                  {from ? <AmountText value={from.available_amount} currency={from.currency_code} /> : '—'}
                </span>
              </div>
              <div className="indbank-summary-row">
                <span>收款账户核验</span>
                <span>
                  {recipientErr ? (
                    <StatusTag status="FAILED" />
                  ) : recipient ? (
                    <Space size={6}>
                      <StatusTag status="ACTIVE" />
                      <span>{recipient.payee_name}</span>
                    </Space>
                  ) : (
                    '输入 16 位账号后自动核验'
                  )}
                </span>
              </div>
              <div className="indbank-summary-row">
                <span>本次转出金额</span>
                <span>
                  {validAmount ? (
                    <AmountText value={amount} currency={from?.currency_code ?? 'CNY'} strong />
                  ) : (
                    '—'
                  )}
                </span>
              </div>
              <div className="indbank-summary-row">
                <span>手续费与到账</span>
                <span>0.00 · 行内实时到账</span>
              </div>
              <Typography.Paragraph type="secondary" style={{ fontSize: 12, margin: '12px 0 0', lineHeight: 1.6 }}>
                仅支持同币种活期账户间划转；超出单笔或日累计限额将由服务端拦截。已入账交易不可撤销。
              </Typography.Paragraph>
            </aside>

            {result && (
              <SuccessReceipt title={`转账成功 ${result.txn_no}`} subtitle="资金已实时入账（同币种事务守恒）">
                <Space orientation="vertical" size={2}>
                  <span>
                    金额：<AmountText value={result.amount} currency={result.currency_code} strong />
                    {' → '}
                    {result.counterparty_masked}
                  </span>
                  <span>
                    转出户余额：<AmountText value={result.balance_after} currency={result.currency_code} />
                  </span>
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
