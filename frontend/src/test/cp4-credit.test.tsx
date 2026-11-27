import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import CreditCardPage from '@/features/credit-cards/pages/CreditCardPage';
import { api, BizError } from '@/services/http';
import type { AccountItem, CreditCardBillItem, CreditCardItem } from '@/types/api';

/**
 * CP4 信用卡页测试：概览脱敏渲染 / 还款二次确认与幂等 / 超额还款明确提示。
 */
const CARD: CreditCardItem = {
  public_id: 'cc-1',
  card_no: '6222 **** **** **** 0042',
  product_name: '标准普卡',
  card_level: 'STANDARD',
  total_limit: '10000.00',
  used_limit: '3000.00',
  available_limit: '7000.00',
  bill_day: 5,
  due_day: 25,
  status: 'ACTIVE',
  issued_at: '2026-11-26 10:00:00',
};

const BILL: CreditCardBillItem = {
  public_id: 'bill-1',
  bill_no: 'BILL202612000001',
  bill_period: '202612',
  card_public_id: 'cc-1',
  card_no_masked: '6222 **** **** **** 0042',
  period_start: '2026-11-06',
  period_end: '2026-12-05',
  bill_amount: '3000.00',
  paid_amount: '0.00',
  unpaid_amount: '3000.00',
  due_date: '2026-12-25',
  status: 'UNPAID',
  generated_at: '2026-12-05 01:00:00',
};

const ACCOUNT: AccountItem = {
  public_id: 'acc-1',
  account_no: '6222 **** **** 0001',
  currency_code: 'CNY',
  balance: '50000.00',
  frozen_amount: '0.00',
  available_amount: '50000.00',
  status: 'ACTIVE',
  account_alias: '',
  is_default: true,
  opened_at: '2026-11-24 10:00:00',
};

function mockGet() {
  vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/credit-cards'))
      return Promise.resolve({ cards: [CARD], applications: [] });
    if (url.includes('/card-products')) return Promise.resolve({ list: [] });
    if (url.includes('/accounts'))
      return Promise.resolve({ list: [ACCOUNT], total: 1, page: 1, size: 100 });
    if (url.includes('/credit-card-bills'))
      return Promise.resolve({ list: [BILL], total: 1, page: 1, size: 20 });
    return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
  });
}

function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/portal/credit-cards']}>
        <CreditCardPage />
      </MemoryRouter>
    </App>,
  );
}

describe('CreditCardPage（CP4 信用卡）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('概览渲染脱敏卡号与额度', async () => {
    mockGet();
    renderPage();
    expect(await screen.findByText('标准普卡（6222 **** **** **** 0042）')).toBeInTheDocument();
    expect(screen.getByText('可用额度')).toBeInTheDocument();
  });

  it('还款走二次确认且带幂等选项', async () => {
    mockGet();
    const post = vi.spyOn(api, 'post').mockResolvedValue({
      txn_no: 'TXN202612060000000001',
      bill_id: 'bill-1',
      amount: '3000.00',
      bill_status: 'PAID',
      unpaid_amount: '0.00',
      available_limit: '10000.00',
      balance_after: '47000.00',
      txn_time: '2026-12-06 12:00:00',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByText('账单与还款'));
    await user.click(await screen.findByRole('button', { name: /还\s*款/ }));
    // 账单筛选 Select 与还款 Modal 账户 Select 并存：取最后一个（Modal 内）
    const combos = screen.getAllByRole('combobox');
    await user.click(combos[combos.length - 1]);
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 50000.00）'));
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    expect((await screen.findAllByText('确认还款？')).length).toBeGreaterThan(0);
    expect(screen.getByText('还款即时恢复信用卡可用额度；不可撤销。')).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: '确认还款' }));
    expect(post).toHaveBeenCalledWith(
      '/v1/credit-card-payments',
      {
        bill_id: 'bill-1',
        account_id: 'acc-1',
        amount: '3000.00',
        trade_password: '135790',
      },
      { idempotent: true },
    );
  });

  it('超未还金额被后端拒绝时展示明确原因', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockRejectedValue(
      new BizError(40002, '还款金额不得超过未还金额 3000.00 元', 400),
    );
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByText('账单与还款'));
    await user.click(await screen.findByRole('button', { name: /还\s*款/ }));
    // 账单筛选 Select 与还款 Modal 账户 Select 并存：取最后一个（Modal 内）
    const combos = screen.getAllByRole('combobox');
    await user.click(combos[combos.length - 1]);
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 50000.00）'));
    const amountInput = screen.getByDisplayValue('3000.00');
    await user.clear(amountInput);
    await user.type(amountInput, '9999.00');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    await user.click(await screen.findByRole('button', { name: '确认还款' }));
    expect(
      await screen.findByText('还款金额不得超过未还金额 3000.00 元'),
    ).toBeInTheDocument();
  });
});