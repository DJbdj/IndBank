import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import AmountText from '@/components/AmountText';
import CurrencyBadge from '@/components/CurrencyBadge';
import PageHeader from '@/components/PageHeader';
import StatusTag from '@/components/StatusTag';
import SuccessReceipt from '@/components/SuccessReceipt';
import AccountListPage from '@/features/accounts/pages/AccountListPage';
import CardsPage from '@/features/cards/pages/CardsPage';
import CreditCardPage from '@/features/credit-cards/pages/CreditCardPage';
import ForexPage from '@/features/forex/pages/ForexPage';
import { api } from '@/services/http';
import type { AccountItem, CardItem, CreditCardItem, FxRatesResult } from '@/types/api';

const ACC_CNY: AccountItem = {
  public_id: 'acc-1',
  account_no: '6222 **** **** 0001',
  currency_code: 'CNY',
  balance: '12345.67',
  frozen_amount: '0.00',
  available_amount: '12345.67',
  status: 'ACTIVE',
  account_alias: '主钱包',
  is_default: true,
  opened_at: '2026-11-24 10:00:00',
};

const LOST_CARD: CardItem = {
  public_id: 'card-1',
  card_no: '6222 **** **** **** 1005',
  status: 'LOST',
  issued_at: '2026-11-24 10:00:00',
  account_public_id: 'acc-1',
  account_no: '6222 **** **** 0001',
  currency_code: 'HKD',
  account_status: 'LOST',
};

const CC: CreditCardItem = {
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

const RATES: FxRatesResult = {
  batch: {
    source_type: 'auto_boc',
    published_at: '2026-12-08 09:00:00',
    quote_unit: 100,
    source_name: '中国银行外汇牌价',
  },
  expired: false,
  list: [
    {
      currency_code: 'USD',
      currency_cn_name: '美元',
      spot_buy: '710.00000000',
      spot_sell: '713.00000000',
      boc_conversion: '711.50000000',
      norm_spot_buy: '7.10000000',
      norm_spot_sell: '7.13000000',
    },
  ],
};

describe('Wise / ZA Bank 动效与微交互', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('PageHeader、CurrencyBadge 矢量徽标与 StatusTag 状态灯正常渲染', () => {
    const { container } = render(
      <div>
        <PageHeader title="测试页头" description="标准副说明" />
        <CurrencyBadge code="USD" showName />
        <StatusTag status="ACTIVE" />
      </div>,
    );
    expect(screen.getByText('测试页头')).toBeInTheDocument();
    expect(screen.getByText('USD')).toBeInTheDocument();
    expect(screen.getByText('美元')).toBeInTheDocument();
    expect(container.querySelector('.indbank-ccy-badge svg')).toBeInTheDocument();
    expect(container.querySelector('.indbank-status-pill.indbank-status-success .indbank-status-dot')).toBeInTheDocument();
  });

  it('AmountText 支持隐私模糊与电子回单 SVG 渲染', () => {
    const { container } = render(
      <div>
        <AmountText value="12345.67" currency="CNY" masked />
        <SuccessReceipt title="转账成功 TXN001">
          <span>回单明细</span>
        </SuccessReceipt>
      </div>,
    );
    expect(container.querySelector('.indbank-sensitive.is-masked')).toBeInTheDocument();
    expect(container.querySelector('.indbank-check-svg path')).toBeInTheDocument();
    expect(screen.getByText('转账成功 TXN001')).toBeInTheDocument();
  });

  it('AccountListPage 多币种胶囊条与隐私眼睛切换生效', async () => {
    vi.spyOn(api, 'get').mockResolvedValue({ list: [ACC_CNY], total: 1, page: 1, size: 20 });
    const user = userEvent.setup();
    const { container } = render(
      <App>
        <MemoryRouter>
          <AccountListPage />
        </MemoryRouter>
      </App>,
    );
    expect(await screen.findByLabelText('多币种账户速览')).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: '隐藏金额' }));
    expect(container.querySelectorAll('.indbank-sensitive.is-masked').length).toBeGreaterThan(0);
    await user.click(screen.getByRole('button', { name: '显示金额' }));
    expect(container.querySelectorAll('.indbank-sensitive.is-masked').length).toBe(0);
  });

  it('ForexPage Wise 互换按钮切换购汇/结汇方向', async () => {
    vi.spyOn(api, 'get').mockImplementation((url: string) => {
      if (url.includes('/fx/rates')) return Promise.resolve(RATES);
      return Promise.resolve({ list: [ACC_CNY], total: 1, page: 1, size: 100 });
    });
    const user = userEvent.setup();
    render(
      <App>
        <MemoryRouter>
          <ForexPage />
        </MemoryRouter>
      </App>,
    );
    await screen.findByText('中国银行外汇牌价');
    expect(screen.getByText('转出金额（CNY）')).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: '切换购汇或结汇方向' }));
    expect(screen.getByText('转出金额（USD）')).toBeInTheDocument();
  });

  it('CreditCardPage 3D 翻卡与 CardsPage 挂失磨砂冻结遮罩', async () => {
    vi.spyOn(api, 'get').mockImplementation((url: string) => {
      if (url.includes('/credit-cards')) return Promise.resolve({ cards: [CC], applications: [] });
      if (url.includes('/card-products')) return Promise.resolve({ list: [] });
      if (url.includes('/accounts')) return Promise.resolve({ list: [ACC_CNY], total: 1, page: 1, size: 100 });
      if (url.includes('/cards')) return Promise.resolve({ list: [LOST_CARD] });
      return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
    });
    const user = userEvent.setup();
    const ccView = render(
      <App>
        <MemoryRouter>
          <CreditCardPage />
        </MemoryRouter>
      </App>,
    );
    await user.click(await screen.findByRole('button', { name: /翻转卡背/ }));
    expect(ccView.container.querySelector('.indbank-card-3d.is-flipped')).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: /返回正面/ }));
    expect(ccView.container.querySelector('.indbank-card-3d.is-flipped')).not.toBeInTheDocument();

    const debitView = render(
      <App>
        <MemoryRouter>
          <CardsPage />
        </MemoryRouter>
      </App>,
    );
    expect(await debitView.findByText('已挂失 · 资金保护中')).toBeInTheDocument();
    expect(debitView.container.querySelector('.indbank-freeze-veil')).toBeInTheDocument();
  });
});
