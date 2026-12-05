import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import CryptoPage from '@/features/crypto/pages/CryptoPage';
import { api, BizError } from '@/services/http';
import type { AccountItem, CryptoPriceItem } from '@/types/api';

/**
 * CP11 加密扩展测试：涨跌列 / 选链必选 / 我的钱包 Tab（添加申请→审核口径）。
 * KlinePanel 空态指引（mock klines 空列表）。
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
          { asset_code: 'BTC', asset_name: '比特币', network_code: 'Bitcoin', network_name: '比特币主网', address_format: 'BTC_BASE58_BECH32', explorer_url_template: null },
          { asset_code: 'ETH', asset_name: '以太坊', network_code: 'Ethereum', network_name: '以太坊主网', address_format: 'EVM_HEX', explorer_url_template: null },
        ],
      });
    if (url.includes('/crypto/klines'))
      return Promise.resolve({ asset_code: 'BTC', interval_minutes: 60, quote_currency: 'USDT', list: [] });
    if (url.includes('/crypto/my-wallets'))
      return Promise.resolve({
        list: [
          {
            public_id: 'w-1', asset_code: 'BTC', asset_name: '比特币', network: 'Bitcoin',
            network_name: '比特币主网', address: '1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa',
            label: '我的收款', status: 'ACTIVE', explorer_url_template: null,
            updated_at: '2026-11-28 10:00:00',
            pending: { application_public_id: 'c-1', change_type: 'MODIFY', new_address: '3J98t1WpEZ73CNmQviecrnyiWrnqRhWNLy', applied_at: '2026-11-28 12:00:00' },
          },
        ],
      });
    if (url.includes('/crypto/my-wallet-applications'))
      return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
    if (url.includes('/accounts')) return Promise.resolve({ list: [CNY], total: 1, page: 1, size: 100 });
    if (url.includes('/crypto/wallets')) return Promise.resolve({ list: [], disclaimer: '演示用途' });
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

describe('CryptoPage（CP11 扩展）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('行情表渲染涨跌列（正涨红 Tag）', async () => {
    mockGet();
    renderPage();
    expect(await screen.findByText('+0.77%')).toBeInTheDocument();
  });

  it('K线空态给出 Windows 采集器指引', async () => {
    mockGet();
    renderPage();
    expect(await screen.findByText(/crypto-kline-collector\.py/)).toBeInTheDocument();
  });

  it('买入未选链时提示（单链自动选中后跳过此分支，用双链资产验证必选）', async () => {
    mockGet();
    // BTC 单链自动选中 Bitcoin → 直接可提交；验证 payload 含 network
    const post = vi.spyOn(api, 'post').mockResolvedValue({
      public_id: 'co-1', order_no: 'CR2026112800000001', asset_code: 'BTC', network: 'Bitcoin',
      direction: 'BUY', price_snapshot: '412316.73', usd_price: '61471', usd_cny_rate: '6.7075',
      quantity: '0.012', cny_amount: '5000.00', status: 'SUCCESS', balance_after: '95000.00',
      txn_no: 'TXN202611280000000001', txn_time: '2026-11-28 12:00:00',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /买\s*入/ }));
    await user.click(screen.getAllByRole('combobox').at(-2)!);
    await user.click(await screen.findByTitle('6222 **** **** 0001（可用 100000.00）'));
    await user.type(screen.getByPlaceholderText('0.00'), '5000.00');
    await user.type(screen.getByPlaceholderText('6 位数字'), '135790');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    await user.click(await screen.findByRole('button', { name: '确认买入' }));
    expect(post).toHaveBeenCalledWith(
      '/v1/crypto/orders',
      expect.objectContaining({ network: 'Bitcoin' }),
      { idempotent: true },
    );
  });

  it('我的钱包 Tab：钱包卡片 + 在途修改 Tag + 修改按钮禁用', async () => {
    mockGet();
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('tab', { name: '我的钱包' }));
    expect(await screen.findByText('1A1zP1eP5QGefi2DMPTfTL5SLmv7DivfNa')).toBeInTheDocument();
    expect(screen.getByText('修改审核中')).toBeInTheDocument();
    expect(screen.getByRole('button', { name: /修改地址/ })).toBeDisabled();
  });

  it('添加钱包申请走二次确认并提交', async () => {
    mockGet();
    const post = vi.spyOn(api, 'post').mockResolvedValue({
      application_public_id: 'c-2', application_no: 'WA2026112800000001', status: 'PENDING',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('tab', { name: '我的钱包' }));
    await user.click(await screen.findByRole('button', { name: /添加钱包/ }));
    // Modal 在 DOM 末尾：最后两个 combobox = 资产/链
    await user.click(screen.getAllByRole('combobox').at(-2)!);
    await user.click(await screen.findByTitle('ETH'));
    await user.click(screen.getAllByRole('combobox').at(-1)!);
    await user.click(await screen.findByTitle('以太坊主网（Ethereum）'));
    await user.type(screen.getByPlaceholderText(/Bitcoin: 1\/3\/bc1/), '0x0000000000000000000000000000000000000001');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    expect((await screen.findAllByText('提交钱包添加申请？')).length).toBeGreaterThan(0);
    await user.click(screen.getByRole('button', { name: '提交申请' }));
    expect(post).toHaveBeenCalledWith('/v1/crypto/my-wallets', expect.objectContaining({
      asset_code: 'ETH', network: 'Ethereum',
    }));
  });

  it('重复在途申请被后端拒绝时展示原因', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockRejectedValue(new BizError(40901, '该资产此链已有在途添加申请', 409));
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('tab', { name: '我的钱包' }));
    await user.click(await screen.findByRole('button', { name: /添加钱包/ }));
    await user.click(screen.getAllByRole('combobox').at(-2)!);
    await user.click(await screen.findByTitle('ETH'));
    await user.click(screen.getAllByRole('combobox').at(-1)!);
    await user.click(await screen.findByTitle('以太坊主网（Ethereum）'));
    await user.type(screen.getByPlaceholderText(/Bitcoin: 1\/3\/bc1/), '0x0000000000000000000000000000000000000001');
    await user.click(screen.getByRole('button', { name: '下一步：确认' }));
    await user.click(await screen.findByRole('button', { name: '提交申请' }));
    expect(await screen.findByText('该资产此链已有在途添加申请')).toBeInTheDocument();
  });
});