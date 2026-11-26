import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import AccountOpenPage from '@/features/accounts/pages/AccountOpenPage';
import { api, BizError } from '@/services/http';

/**
 * B5 开户申请页测试：vi.spyOn(api) 四态模板。
 * 覆盖：渲染 / 提交调用 / 后端拒绝（重复申请）明确提示。
 */
function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/portal/account-open']}>
        <AccountOpenPage />
      </MemoryRouter>
    </App>,
  );
}

describe('AccountOpenPage（B5 开户申请）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染币种选择与提交按钮', () => {
    renderPage();
    expect(screen.getByText('开户申请')).toBeInTheDocument();
    expect(screen.getByRole('button', { name: '提交开户申请' })).toBeEnabled();
  });

  it('重复申请被后端拒绝时展示明确原因', async () => {
    vi.spyOn(api, 'post').mockRejectedValue(new BizError(40901, '该币种已有待审核开户申请', 409));
    const user = userEvent.setup();
    renderPage();
    // antd Select：点击展开后键盘选择 CNY
    await user.click(screen.getByRole('combobox'));
    await user.click(await screen.findByTitle('CNY 人民币'));
    await user.click(screen.getByRole('button', { name: '提交开户申请' }));
    expect(await screen.findByText('提交失败')).toBeInTheDocument();
    expect(screen.getByText('该币种已有待审核开户申请')).toBeInTheDocument();
  });

  it('提交成功调用 /v1/account-applications', async () => {
    const post = vi
      .spyOn(api, 'post')
      .mockResolvedValue({ public_id: 'x', application_no: 'APP2026112400000001', status: 'PENDING' });
    const user = userEvent.setup();
    renderPage();
    await user.click(screen.getByRole('combobox'));
    await user.click(await screen.findByTitle('CNY 人民币'));
    await user.click(screen.getByRole('button', { name: '提交开户申请' }));
    expect(post).toHaveBeenCalledWith('/v1/account-applications', { currency_code: 'CNY' });
  });
});