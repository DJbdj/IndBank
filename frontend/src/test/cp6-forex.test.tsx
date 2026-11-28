import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import ForexPage from '@/features/forex/pages/ForexPage';
import { api, BizError } from '@/services/http';
import type { AccountItem, FxQuoteResult, FxRatesResult } from '@/types/api';

/**
 * CP6 外汇页测试：牌价渲染 / 报价方向价类型 / 成交幂等 / 过期报价明确提示。
 */
const CNY: AccountItem = {
  public_id: 'acc-cny',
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
const USD: AccountItem = { ...CNY, public_id: 'acc-usd', currency_code: 'USD', account_no: '6222 **** **** 0002' };

const RATES: FxRatesResult = {
  batch: {
    source_type: 'auto_boc',
    published_at: '2026-11-27 22:01:36',
    quote_unit: 100,
    source_name: '中国银行外汇牌价',
  },
  expired: false,
  list: [
    {
      currency_code: 'USD',
      currency_cn_name: '美元',
      spot_buy: '664.44000000',
      spot_sell: '667.23000000',
      boc_conversion: '670.75000000',
      norm_spot_buy: '6.64440000',
      norm_spot_sell: '6.67230000',
    },
  ],
};

const QUOTE: FxQuoteResult = {
  quote_id: 'q-1',
  direction: 'BUY_FOREX',
  from_currency: 'CNY',
  to_currency: 'USD',
  from_amount: '6700.00',
  to_amount_estimated: '1004.15',
  rate: '6.67230000',
  rate_type: 'SPOT_SELL',
  fee: '0.00',
  expires_in: 60,
  batch_source: 'auto_boc',
  batch_published_at: '2026-11-27 22:01:36',
};

function mockGet() {
  vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/fx/rates')) return Promise.resolve(RATES);
    if (url.includes('/accounts'))
      return Promise.resolve({ list: [CNY, USD], total: 2, page: 1, size: 100 });
    return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
  });
}

function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/portal/forex']}>
        <ForexPage />
      </MemoryRouter>
    </App>,
  );
}

describe('ForexPage（CP6 外汇兑换）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染牌价来源与买入/卖出价', async () => {
    mockGet();
    renderPage();
    expect(await screen.findByText('中国银行外汇牌价')).toBeInTheDocument();
    expect(screen.getByText('664.44000000')).toBeInTheDocument();
    expect(screen.getByText('667.23000000')).toBeInTheDocument();
  });

  it('报价后展示现汇卖出价与预计到账', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockResolvedValue(QUOTE);
    const user = userEvent.setup();
    renderPage();
    await screen.findByText('中国银行外汇牌价');
    await user.type(screen.getByPlaceholderText('0.00'), '6700.00');
    await user.click(screen.getByRole('button', { name: /获取报价/ }));
    expect((await screen.findAllByText(/现汇卖出价/)).length).toBeGreaterThan(0);
    expect(screen.getByText(/1004.15/)).toBeInTheDocument();
  });

  it('成交走二次确认且带幂等选项', async () => {
    mockGet();
    const post = vi.spyOn(api, 'post').mockImplementation((url: string) => {
      if (url.includes('/fx/quotes')) return Promise.resolve(QUOTE);
      return Promise.resolve({
        public_id: 'o-1',
        order_no: 'FX2026112700000001',
        txn_no: 'TXN202611270000000001',
        direction: 'BUY_FOREX',
        from_currency: 'CNY',
        to_currency: 'USD',
        from_amount: '6700.00',
        to_amount: '1004.15',
        rate_snapshot: '6.67230000',
        rounding_diff: '0.00',
        cny_equivalent: '6700.00',
        fee: '0.00',
        status: 'SUCCESS',
        balance_after: '93300.00',
        to_balance_after: '1004.15',
        txn_time: '2026-11-27 22:10:00',
      });
    });
    const user = userEvent.setup();
    renderPage();
    await screen.findByText('中国银行外汇牌价');
    await user.type(screen.getByPlaceholderText('0.00'), '6700.00');
    await user.click(screen.getByRole('button', { name: /获取报价/ }));
    await user.type(await screen.findByPlaceholderText('交易密码（6 位数字）'), '135790');
    await user.click(screen.getByRole('button', { name: /确认兑换/ }));
    expect((await screen.findAllByText('确认兑换？')).length).toBeGreaterThan(0);
    // 页面「确认兑换」按钮与 confirm 弹窗 okText 同名：取弹窗内（最后一个）
    const btns = screen.getAllByRole('button', { name: '确认兑换' });
    await user.click(btns[btns.length - 1]);
    expect(post).toHaveBeenCalledWith(
      '/v1/fx/orders',
      { quote_id: 'q-1', trade_password: '135790' },
      { idempotent: true },
    );
  });

  it('过期报价被后端拒绝时展示明确原因', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockImplementation((url: string) => {
      if (url.includes('/fx/quotes')) return Promise.resolve(QUOTE);
      return Promise.reject(new BizError(40005, '报价已过期，请重新获取报价', 400));
    });
    const user = userEvent.setup();
    renderPage();
    await screen.findByText('中国银行外汇牌价');
    await user.type(screen.getByPlaceholderText('0.00'), '6700.00');
    await user.click(screen.getByRole('button', { name: /获取报价/ }));
    await user.type(await screen.findByPlaceholderText('交易密码（6 位数字）'), '135790');
    await user.click(screen.getByRole('button', { name: /确认兑换/ }));
    await screen.findAllByText('确认兑换？');
    const btns2 = screen.getAllByRole('button', { name: '确认兑换' });
    await user.click(btns2[btns2.length - 1]);
    expect(await screen.findByText('报价已过期，请重新获取报价')).toBeInTheDocument();
  });
});