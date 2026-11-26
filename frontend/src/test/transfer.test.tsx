import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import TransferPage from '@/features/transfers/pages/TransferPage';
import { api, BizError } from '@/services/http';
import type { AccountItem, TransferResult } from '@/types/api';

/**
 * B6 转账页测试：vi.spyOn(api) 四态模板。
 * 覆盖：渲染 / 二次确认关键内容 / 余额不足明确提示 / 成功调用带幂等选项。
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

const RESULT: TransferResult = {
  public_id: 'txn-1',
  txn_no: 'TXN202611250000000001',
  amount: '100.00',
  currency_code: 'CNY',
  status: 'SUCCESS',
  counterparty_masked: '6222 **** **** 0002',
  txn_time: '2026-11-25 10:00:00',
  balance_after: '900.00',
};

function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/portal/transfers']}>
        <TransferPage />
      </MemoryRouter>
    </App>,
  );
}

function mockAccounts() {
  vi.spyOn(api, 'get').mockResolvedValue({ list: [ACCOUNT], total: 1, page: 1, size: 20 });
}

async function fillForm(user: ReturnType<typeof userEvent.setup>) {
  await user.click(screen.getByRole('combobox'));
  await user.click(await screen.findByTitle('6222 **** **** 0001（CNY 可用 1000.00）'));
  await user.type(screen.getByPlaceholderText('行内账户账号'), '6222020000000002');
  await user.type(screen.getByPlaceholderText('0.00'), '100.00');
  await user.type(screen.getByPlaceholderText('6 位数字'), '123456');
}

describe('TransferPage（B6 转账）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('加载账户后渲染表单与提交按钮', async () => {
    mockAccounts();
    renderPage();
    expect(await screen.findByRole('button', { name: '提交转账' })).toBeEnabled();
    expect(screen.getByText('同币种实时转账；单笔与日累计限额校验；重复提交由幂等键防护。')).toBeInTheDocument();
  });

  it('余额不足被后端拒绝时展示明确原因', async () => {
    mockAccounts();
    vi.spyOn(api, 'post').mockImplementation((url: string) => {
      if (url.includes('validate-recipient'))
        return Promise.resolve({
          exists: true,
          account_no_masked: '6222 **** **** 0002',
          payee_name: '演*乙',
          currency_code: 'CNY',
          status: 'ACTIVE',
        });
      return Promise.reject(new BizError(40004, '可用余额不足', 400));
    });
    const user = userEvent.setup();
    renderPage();
    await screen.findByRole('button', { name: '提交转账' });
    await fillForm(user);
    await user.click(screen.getByRole('button', { name: '提交转账' }));
    // 二次确认显示关键内容（confirm 标题双层渲染，用 findAllByText）
    expect((await screen.findAllByText('确认转账？')).length).toBeGreaterThan(0);
    expect(screen.getByText('转账即时生效，成功后不可撤销（仅可冲正）。')).toBeInTheDocument();
    await user.click(screen.getByRole('button', { name: '确认转账' }));
    expect(await screen.findByText('可用余额不足')).toBeInTheDocument();
  });

  it('成功转账调用 /v1/transfers 且带幂等选项', async () => {
    mockAccounts();
    const post = vi.spyOn(api, 'post').mockImplementation((url: string) => {
      if (url.includes('validate-recipient'))
        return Promise.resolve({
          exists: true,
          account_no_masked: '6222 **** **** 0002',
          payee_name: '演*乙',
          currency_code: 'CNY',
          status: 'ACTIVE',
        });
      return Promise.resolve(RESULT);
    });
    const user = userEvent.setup();
    renderPage();
    await screen.findByRole('button', { name: '提交转账' });
    await fillForm(user);
    await user.click(screen.getByRole('button', { name: '提交转账' }));
    await user.click(await screen.findByRole('button', { name: '确认转账' }));
    expect(await screen.findByText('转账成功 TXN202611250000000001')).toBeInTheDocument();
    expect(post).toHaveBeenCalledWith(
      '/v1/transfers',
      {
        from_account_id: 'acc-1',
        to_account_no: '6222020000000002',
        amount: '100.00',
        trade_password: '123456',
        remark: undefined,
      },
      { idempotent: true },
    );
  });
});