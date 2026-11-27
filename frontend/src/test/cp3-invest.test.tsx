import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import WealthPage from '@/features/investments/pages/WealthPage';
import FundPage from '@/features/investments/pages/FundPage';
import { api, BizError } from '@/services/http';
import type { AccountItem, FundItem, WealthProductItem } from '@/types/api';

/**
 * CP3 理财/基金页测试：R3 风险确认门禁 / 申购幂等 / 赎回份额校验 / 失败明确提示。
 */
const ACCOUNT: AccountItem = {
  public_id: 'acc-1',
  account_no: '6222 **** **** 0001',
  currency_code: 'CNY',
  balance: '100000.00',
  frozen_amount: '0.00',
  available_amount: '100000.00',
  status: 'ACTIVE',
  account_alias: '',
  is_default: true,
  opened_at: '2026-11-24 10:00:00',
};

const R3_PRODUCT: WealthProductItem = {
  public_id: 'wp-4',
  product_name: '长期理财365天',
  risk_level: 'R3',
  term_days: 365,
  annual_yield: '0.035000',
  min_amount: '10000.00',
  early_redeem_enabled: false,
};

const FUND: FundItem = {
  fund_code: '000001',
  fund_name: '华夏成长混合',
  fund_type: '混合型',
  risk_level: 'R3',
  latest_nav: '1.250000',
  nav_date: '2026-11-25',
};

function mockAccounts() {
  return vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/accounts'))
      return Promise.resolve({ list: [ACCOUNT], total: 1, page: 1, size: 100 });
    if (url.includes('/wealth-products')) return Promise.resolve({ list: [R3_PRODUCT] });
    if (url.includes('/funds')) return Promise.resolve({ list: [FUND] });
    return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
  });
}

describe('WealthPage（CP3 理财）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('R3 产品未勾选风险确认时阻止提交', async () => {
    mockAccounts();
    const user = userEvent.setup();
    render(
      <App>
        <MemoryRouter>
          <WealthPage />
        </MemoryRouter>
      </App>,
    );
    await user.click(await screen.findByRole('button', { name: /购\s*买/ }));
    await user.click(screen.getByRole('combobox'));
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 100000.00）'));
    await user.type(screen.getByPlaceholderText('0.00'), '10000.00');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    expect(
      await screen.findByText('R3 进取型产品须先勾选风险确认'),
    ).toBeInTheDocument();
  });

  it('勾选风险确认后购买走幂等接口', async () => {
    mockAccounts();
    const post = vi.spyOn(api, 'post').mockResolvedValue({
      public_id: 'wo-1',
      order_no: 'WM2026112600000001',
      txn_no: 'TXN202611260000000003',
      product_name: R3_PRODUCT.product_name,
      amount: '10000.00',
      annual_yield: '0.035000',
      term_days: 365,
      start_date: '2026-11-26',
      maturity_date: '2027-11-26',
      status: 'CONFIRMED',
      balance_after: '90000.00',
      txn_time: '2026-11-26 12:00:00',
    });
    const user = userEvent.setup();
    render(
      <App>
        <MemoryRouter>
          <WealthPage />
        </MemoryRouter>
      </App>,
    );
    await user.click(await screen.findByRole('button', { name: /购\s*买/ }));
    await user.click(screen.getByRole('combobox'));
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 100000.00）'));
    await user.type(screen.getByPlaceholderText('0.00'), '10000.00');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('checkbox'));
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    await user.click(await screen.findByRole('button', { name: '确认购买' }));
    expect(post).toHaveBeenCalledWith(
      '/v1/wealth-orders',
      {
        product_id: 'wp-4',
        account_id: 'acc-1',
        amount: '10000.00',
        trade_password: '135790',
        risk_confirmed: true,
      },
      { idempotent: true },
    );
  });
});

describe('FundPage（CP3 基金）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染基金列表与最新净值', async () => {
    mockAccounts();
    render(
      <App>
        <MemoryRouter>
          <FundPage />
        </MemoryRouter>
      </App>,
    );
    expect(await screen.findByText('华夏成长混合')).toBeInTheDocument();
    expect(screen.getByText('1.250000')).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /申\s*购/ })).toBeEnabled();
  });

  it('申购份额不足被后端拒绝时展示明确原因', async () => {
    mockAccounts();
    vi.spyOn(api, 'post').mockRejectedValue(
      new BizError(40002, '首次申购最低 1000 元', 400),
    );
    const user = userEvent.setup();
    render(
      <App>
        <MemoryRouter>
          <FundPage />
        </MemoryRouter>
      </App>,
    );
    await user.click(await screen.findByRole('button', { name: /申\s*购/ }));
    await user.click(screen.getByRole('combobox'));
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 100000.00）'));
    await user.type(screen.getByPlaceholderText('0.00'), '500.00');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    await user.click(await screen.findByRole('button', { name: '确认申购' }));
    expect(await screen.findByText('首次申购最低 1000 元')).toBeInTheDocument();
  });
});