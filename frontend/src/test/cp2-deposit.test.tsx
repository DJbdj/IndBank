import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import DepositPage from '@/features/deposits/pages/DepositPage';
import { api, BizError } from '@/services/http';
import { ratePercent } from '@/utils/rate';
import type { AccountItem, DepositContractItem, DepositProductItem } from '@/types/api';

/**
 * CP2 存款页测试：产品渲染 / 存入二次确认 / 提前支取风险提示 / 幂等选项。
 * ratePercent 纯字符串移位单测（AGENTS §4 禁浮点）。
 */
const PRODUCT: DepositProductItem = {
  public_id: 'dp-1',
  product_name: '整存整取12个月',
  term_months: 12,
  annual_rate: '0.015000',
  min_amount: '1000.00',
  currency_code: 'CNY',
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

const CONTRACT: DepositContractItem = {
  public_id: 'dc-1',
  contract_no: 'DEP2026112600000001',
  product_name: '整存整取12个月',
  principal: '10000.00',
  annual_rate: '0.015000',
  term_months: 12,
  start_date: '2026-11-26',
  maturity_date: '2027-11-26',
  expected_interest: '150.00',
  status: 'ACTIVE',
  account_no_masked: '6222 **** **** 0001',
  created_at: '2026-11-26 12:00:00',
};

function mockGet(contracts: DepositContractItem[] = []) {
  vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/deposit-products')) return Promise.resolve({ list: [PRODUCT] });
    if (url.includes('/accounts'))
      return Promise.resolve({ list: [ACCOUNT], total: 1, page: 1, size: 100 });
    if (url.includes('/deposits'))
      return Promise.resolve({ list: contracts, total: contracts.length, page: 1, size: 20 });
    return Promise.resolve({ list: [] });
  });
}

function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/portal/deposits']}>
        <DepositPage />
      </MemoryRouter>
    </App>,
  );
}

describe('ratePercent（纯字符串利率展示）', () => {
  it('小数右移两位并去尾零', () => {
    expect(ratePercent('0.015000')).toBe('1.5%');
    expect(ratePercent('0.002000')).toBe('0.2%');
    expect(ratePercent('0.020000')).toBe('2%');
    expect(ratePercent('1.000000')).toBe('100%');
    expect(ratePercent('0.000001')).toBe('0.0001%');
  });
});

describe('DepositPage（CP2 存款）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染产品与利率百分比', async () => {
    mockGet();
    renderPage();
    expect(await screen.findByText('整存整取12个月')).toBeInTheDocument();
    expect(screen.getByText('1.5%')).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /存\s*入/ })).toBeEnabled();
  });

  it('存入走二次确认且带幂等选项', async () => {
    mockGet();
    const post = vi.spyOn(api, 'post').mockResolvedValue({
      public_id: 'dc-1',
      contract_no: 'DEP2026112600000001',
      txn_no: 'TXN202611260000000002',
      product_name: PRODUCT.product_name,
      principal: '10000.00',
      annual_rate: '0.015000',
      term_months: 12,
      start_date: '2026-11-26',
      maturity_date: '2027-11-26',
      status: 'ACTIVE',
      balance_after: '40000.00',
      txn_time: '2026-11-26 12:00:00',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /存\s*入/ }));
    // Modal 内账户 Select
    await user.click(screen.getByRole('combobox'));
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 50000.00）'));
    await user.type(screen.getByPlaceholderText('0.00'), '10000.00');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    expect((await screen.findAllByText('确认存入定期？')).length).toBeGreaterThan(0);
    expect(
      screen.getByText('到期前支取按活期利率计息（BR-DEP-03）；到期自动本息入账。'),
    ).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: '确认存入' }));
    expect(post).toHaveBeenCalledWith(
      '/v1/deposits',
      {
        product_id: 'dp-1',
        account_id: 'acc-1',
        amount: '10000.00',
        trade_password: '135790',
      },
      { idempotent: true },
    );
  });

  it('未到期支取被拒绝时展示明确原因', async () => {
    mockGet([CONTRACT]);
    vi.spyOn(api, 'post').mockRejectedValue(
      new BizError(40902, '尚未到期（到期日 2027-11-26），如需提前支取请使用提前支取（按活期利率计息）', 409),
    );
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByText('我的合同'));
    await user.click(await screen.findByRole('button', { name: '到期支取' }));
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    await user.click(await screen.findByRole('button', { name: '确认支取' }));
    expect(
      await screen.findByText(
        '尚未到期（到期日 2027-11-26），如需提前支取请使用提前支取（按活期利率计息）',
      ),
    ).toBeInTheDocument();
  });
});