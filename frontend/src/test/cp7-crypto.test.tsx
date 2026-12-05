import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import CryptoPage from '@/features/crypto/pages/CryptoPage';
import { api, BizError } from '@/services/http';
import type { AccountItem, CryptoPriceItem } from '@/types/api';

/**
 * CP7 加密页测试：行情渲染 / 买入幂等 / 超持仓卖出明确提示 / 演示钱包免责。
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

const BTC: CryptoPriceItem = {
  asset_code: 'BTC',
  asset_name: '比特币',
  display_decimals: 8,
  usd_price: '61471.00000000',
  quote_currency: 'USD',
  usd_cny_rate: '6.70750000',
  cny_reference_price: '412316.73250000',
  source: 'manual',
  collected_at: '2026-11-27 22:20:00',
  expired: false,
  prev_usd_price: '61000.00000000',
  change_pct: '0.77',
};

function mockGet() {
  vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/crypto/prices')) return Promise.resolve({ list: [BTC], ttl_minutes: 30 });
    if (url.includes('/crypto/networks'))
      return Promise.resolve({
        list: [
          {
            asset_code: 'BTC',
            asset_name: '比特币',
            network_code: 'Bitcoin',
            network_name: '比特币主网',
            address_format: 'BTC_BASE58_BECH32',
            explorer_url_template: 'https://www.blockchain.com/btc/address/{addr}',
          },
        ],
      });
    if (url.includes('/crypto/klines'))
      return Promise.resolve({ asset_code: 'BTC', interval_minutes: 60, quote_currency: 'USDT', list: [] });
    if (url.includes('/accounts'))
      return Promise.resolve({ list: [CNY], total: 1, page: 1, size: 100 });
    if (url.includes('/crypto/wallets'))
      return Promise.resolve({
        list: [
          {
            asset_code: 'BTC',
            asset_name: '比特币',
            network: 'Bitcoin',
            address: '1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa',
            label: 'BTC 演示地址',
            explorer_url_template: 'https://www.blockchain.com/btc/address/{addr}',
          },
        ],
        disclaimer: '演示用途，非充值入口；链上余额不并入模拟持仓。',
      });
    return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
  });
}

function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/portal/crypto']}>
        <CryptoPage />
      </MemoryRouter>
    </App>,
  );
}

describe('CryptoPage（CP7 加密货币）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染行情与 CNY 参考价', async () => {
    mockGet();
    renderPage();
    expect(await screen.findByText('比特币')).toBeInTheDocument();
    expect(screen.getByText('61471.00000000')).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /买\s*入/ })).toBeEnabled();
  });

  it('买入走二次确认且带幂等选项', async () => {
    mockGet();
    const post = vi.spyOn(api, 'post').mockResolvedValue({
      public_id: 'co-1',
      order_no: 'CR2026112700000001',
      asset_code: 'BTC',
      network: 'Bitcoin',
      direction: 'BUY',
      price_snapshot: '412316.73250000',
      usd_price: '61471.00000000',
      usd_cny_rate: '6.70750000',
      quantity: '0.01212660',
      cny_amount: '5000.00',
      status: 'SUCCESS',
      balance_after: '95000.00',
      txn_no: 'TXN202611270000000002',
      txn_time: '2026-11-27 22:25:00',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /买\s*入/ }));
    // CP11：Modal 内两个 combobox（结算账户 + 交易链）+ K线面板两个，取 Modal 内第一个
    await user.click(screen.getAllByRole('combobox').at(-2)!);
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 100000.00）'));
    await user.type(screen.getByPlaceholderText('0.00'), '5000.00');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    expect((await screen.findAllByText('确认模拟买入？')).length).toBeGreaterThan(0);
    await user.click(screen.getByRole('button', { name: '确认买入' }));
    expect(post).toHaveBeenCalledWith(
      '/v1/crypto/orders',
      {
        asset_code: 'BTC',
        account_id: 'acc-cny',
        network: 'Bitcoin',
        direction: 'BUY',
        amount: '5000.00',
        quantity: undefined,
        trade_password: '135790',
      },
      { idempotent: true },
    );
  });

  it('超持仓卖出被后端拒绝时展示明确原因', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockRejectedValue(new BizError(40004, '卖出数量超过持仓', 400));
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /卖\s*出/ }));
    await user.click(screen.getAllByRole('combobox').at(-2)!);
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 100000.00）'));
    await user.type(screen.getByPlaceholderText('0.00000000'), '999.00000000');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    await user.click(await screen.findByRole('button', { name: '确认卖出' }));
    expect(await screen.findByText('卖出数量超过持仓')).toBeInTheDocument();
  });

  it('演示钱包展示免责与非充值提示', async () => {
    mockGet();
    const user = userEvent.setup();
    renderPage();
    await screen.findByText('比特币');
    await user.click(screen.getByText('演示钱包'));
    expect(await screen.findByText('演示用途，非充值入口')).toBeInTheDocument();
    expect(screen.getByText('1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa')).toBeInTheDocument();
  });
});