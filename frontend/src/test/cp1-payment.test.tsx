import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import PaymentPage from '@/features/payments/pages/PaymentPage';
import LimitsPage from '@/features/payments/pages/LimitsPage';
import { api, BizError } from '@/services/http';
import type { AccountItem, LimitItem, MerchantItem, PaymentResult } from '@/types/api';

/**
 * CP1 消费/限额页测试：vi.spyOn(api) 四态模板（与 B6 transfer.test 同源）。
 * 覆盖：双通道渲染 / 二次确认关键内容 / 余额不足明确提示 / 幂等选项 / 限额调整校验。
 */
const ACCOUNT: AccountItem = {
  public_id: 'acc-1',
  account_no: '6222 **** **** 0001',
  currency_code: 'CNY',
  balance: '1000.00',
  frozen_amount: '0.00',
  available_amount: '1000.00',
  status: 'ACTIVE',
  account_alias: '',
  is_default: true,
  opened_at: '2026-11-24 10:00:00',
};

const MERCHANT: MerchantItem = {
  public_id: 'm-1',
  merchant_name: '示例餐饮A',
  category: '餐饮',
};

const PAY_RESULT: PaymentResult = {
  public_id: 'txn-1',
  txn_no: 'TXN202611260000000001',
  channel: 'DEBIT',
  amount: '50.00',
  currency_code: 'CNY',
  status: 'SUCCESS',
  merchant_name: '示例餐饮A',
  txn_time: '2026-11-26 12:00:00',
  balance_after: '950.00',
};

function mockGet() {
  vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/accounts'))
      return Promise.resolve({ list: [ACCOUNT], total: 1, page: 1, size: 100 });
    if (url.includes('/credit-cards'))
      return Promise.resolve({ cards: [], applications: [] });
    if (url.includes('/merchants'))
      return Promise.resolve({ list: [MERCHANT], total: 1, page: 1, size: 100 });
    return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
  });
}

function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/portal/payments']}>
        <PaymentPage />
      </MemoryRouter>
    </App>,
  );
}

async function fillForm(user: ReturnType<typeof userEvent.setup>) {
  // 账户 Select（第一个 combobox）
  const combos = screen.getAllByRole('combobox');
  await user.click(combos[0]);
  await user.click(await screen.findByTitle('6222 **** **** 0001（可用 1000.00）'));
  // 商户 Select（第二个 combobox）
  await user.click(combos[1]);
  await user.click(await screen.findByTitle('示例餐饮A（餐饮）'));
  await user.type(screen.getByPlaceholderText('0.00'), '50.00');
  await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
}

describe('PaymentPage（CP1 商户消费）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('加载后渲染双通道与提交按钮', async () => {
    mockGet();
    renderPage();
    expect(await screen.findByRole('button', { name: '提交消费' })).toBeEnabled();
    expect(screen.getByText('借记账户')).toBeInTheDocument();
    expect(screen.getByText('信用卡')).toBeInTheDocument();
  });

  it('余额不足被后端拒绝时展示明确原因', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockRejectedValue(new BizError(40004, '可用余额不足', 400));
    const user = userEvent.setup();
    renderPage();
    await screen.findByRole('button', { name: '提交消费' });
    await fillForm(user);
    await user.click(screen.getByRole('button', { name: '提交消费' }));
    expect((await screen.findAllByText('确认消费？')).length).toBeGreaterThan(0);
    expect(screen.getByText('消费即时生效，成功后不可撤销（仅可冲正）。')).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: '确认支付' }));
    expect(await screen.findByText('可用余额不足')).toBeInTheDocument();
  });

  it('成功消费调用 /v1/payments 且带幂等选项', async () => {
    mockGet();
    const post = vi.spyOn(api, 'post').mockResolvedValue(PAY_RESULT);
    const user = userEvent.setup();
    renderPage();
    await screen.findByRole('button', { name: '提交消费' });
    await fillForm(user);
    await user.click(screen.getByRole('button', { name: '提交消费' }));
    await user.click(await screen.findByRole('button', { name: '确认支付' }));
    expect(await screen.findByText('消费成功 TXN202611260000000001')).toBeInTheDocument();
    expect(post).toHaveBeenCalledWith(
      '/v1/payments',
      {
        channel: 'DEBIT',
        source_id: 'acc-1',
        merchant_id: 'm-1',
        amount: '50.00',
        trade_password: '135790',
        remark: undefined,
      },
      { idempotent: true },
    );
  });
});

const LIMIT: LimitItem = {
  txn_type: 'TRANSFER',
  per_txn_limit: '50000.00',
  daily_limit: '200000.00',
  per_txn_max: '500000.00',
  daily_max: '1000000.00',
  used_today: '100.00',
  is_enabled: true,
};

describe('LimitsPage（CP1 限额调整）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染四类限额与调整入口', async () => {
    vi.spyOn(api, 'get').mockResolvedValue({ list: [LIMIT] });
    render(
      <App>
        <MemoryRouter>
          <LimitsPage />
        </MemoryRouter>
      </App>,
    );
    expect(await screen.findByText('转账')).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /调\s*整/ })).toBeEnabled();
  });

  it('超系统上限被后端拒绝时展示明确原因', async () => {
    vi.spyOn(api, 'get').mockResolvedValue({ list: [LIMIT] });
    vi.spyOn(api, 'put').mockRejectedValue(
      new BizError(40003, '单笔限额不得超过系统上限 500000.00 元', 400),
    );
    const user = userEvent.setup();
    render(
      <App>
        <MemoryRouter>
          <LimitsPage />
        </MemoryRouter>
      </App>,
    );
    await user.click(await screen.findByRole('button', { name: /调\s*整/ }));
    const inputs = screen.getAllByRole('textbox');
    await user.clear(inputs[0]);
    await user.type(inputs[0], '999999');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '确认调整' }));
    expect(
      await screen.findByText('单笔限额不得超过系统上限 500000.00 元'),
    ).toBeInTheDocument();
  });
});