import { render, screen, waitFor } from '@testing-library/react';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import CryptoPage from '@/features/crypto/pages/CryptoPage';
import { api } from '@/services/http';
import type { CryptoPriceItem } from '@/types/api';

/**
 * CP12 行情自动刷新：60s 触发第二次 fetch / 页面隐藏时暂停 / 恢复可见立即刷新 / 卸载清 timer。
 * 只 fake setInterval/clearInterval，不影响 Promise 与 waitFor 的真实定时器。
 */
const BTC: CryptoPriceItem = {
  asset_code: 'BTC',
  asset_name: '比特币',
  display_decimals: 8,
  usd_price: '61471.00000000',
  quote_currency: 'USDT',
  usd_cny_rate: '6.70750000',
  cny_reference_price: '412316.73250000',
  source: 'okx',
  collected_at: '2026-12-07 10:00:00',
  expired: false,
  prev_usd_price: null,
  change_pct: null,
};

function priceCalls(spy: ReturnType<typeof mockGet>) {
  return spy.mock.calls.filter((c) => String(c[0]).includes('/crypto/prices')).length;
}

function mockGet() {
  return vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/crypto/prices')) return Promise.resolve({ list: [BTC], ttl_minutes: 60 });
    if (url.includes('/crypto/wallets')) return Promise.resolve({ list: [], disclaimer: '' });
    if (url.includes('/crypto/networks')) return Promise.resolve({ list: [] });
    if (url.includes('/crypto/klines'))
      return Promise.resolve({ asset_code: 'BTC', interval_minutes: 60, quote_currency: 'USDT', list: [] });
    return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
  });
}

function setHidden(hidden: boolean) {
  Object.defineProperty(document, 'hidden', { configurable: true, get: () => hidden });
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

describe('CryptoPage（CP12 行情自动刷新）', () => {
  afterEach(() => {
    vi.useRealTimers();
    vi.restoreAllMocks();
    setHidden(false);
  });

  it('每 60s 再次请求 /crypto/prices，并展示来源', async () => {
    vi.useFakeTimers({ toFake: ['setInterval', 'clearInterval'] });
    const spy = mockGet();
    renderPage();
    expect(await screen.findByText('比特币')).toBeInTheDocument();
    const before = priceCalls(spy);
    vi.advanceTimersByTime(60_000);
    await waitFor(() => expect(priceCalls(spy)).toBe(before + 1));
    expect(screen.getAllByText(/源 okx/).length).toBeGreaterThan(0);
  });

  it('页面隐藏时暂停，恢复可见立即刷新一次', async () => {
    vi.useFakeTimers({ toFake: ['setInterval', 'clearInterval'] });
    const spy = mockGet();
    renderPage();
    await screen.findByText('比特币');
    const before = priceCalls(spy);
    setHidden(true);
    vi.advanceTimersByTime(120_000);
    expect(priceCalls(spy)).toBe(before);
    setHidden(false);
    document.dispatchEvent(new Event('visibilitychange'));
    await waitFor(() => expect(priceCalls(spy)).toBe(before + 1));
  });

  it('卸载后不再请求', async () => {
    vi.useFakeTimers({ toFake: ['setInterval', 'clearInterval'] });
    const spy = mockGet();
    const view = renderPage();
    await screen.findByText('比特币');
    const before = priceCalls(spy);
    view.unmount();
    vi.advanceTimersByTime(180_000);
    expect(priceCalls(spy)).toBe(before);
  });
});
