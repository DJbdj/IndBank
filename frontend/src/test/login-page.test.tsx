import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import LoginPage from '@/features/auth/pages/LoginPage';
import { useAuthStore } from '@/features/auth/store';
import { api, BizError } from '@/services/http';
import type { LoginChallengeResult, LoginResult } from '@/types/api';

/**
 * B3 登录页测试：沿用 health-page 的 vi.spyOn(api) 模板。
 * 覆盖：渲染 / 成功写登录态 / 失败明确提示 / 提交期间禁用（验收表第 2、3 项）。
 */
function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/login']}>
        <LoginPage endpoint="USER" />
      </MemoryRouter>
    </App>,
  );
}

const loginResult: LoginResult = {
  user: {
    public_id: '11111111-1111-4111-8111-111111111111',
    username: 'demo_a',
    real_name: '演**',
    phone: '138****0001',
    must_change_password: false,
    role: 'USER',
  },
  session: {
    public_id: '22222222-2222-4222-8222-222222222222',
    endpoint: 'USER',
    expires_in: 43200,
    idle_timeout: 1800,
  },
};

const submitButton = () => screen.getByRole('button', { name: /登 录/ });

async function fillAndSubmit(username = 'demo_a', password = 'Demo@12345') {
  const user = userEvent.setup();
  renderPage();
  await user.type(screen.getByPlaceholderText('用户名或手机号'), username);
  await user.type(screen.getByPlaceholderText('登录密码'), password);
  await user.click(submitButton());
  return user;
}

describe('LoginPage（B3 最小闭环入口）', () => {
  beforeEach(() => {
    useAuthStore.setState({ user: null, ready: false });
  });
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染双端标识、表单与演示账号提示', () => {
    renderPage();
    expect(screen.getByText('IndBank 个人网上银行')).toBeInTheDocument();
    expect(screen.getByText(/demo_a 或 demo_b/)).toBeInTheDocument();
    expect(submitButton()).toBeEnabled();
  });

  it('登录成功：调用用户端入口并写入登录态', async () => {
    const post = vi.spyOn(api, 'post').mockResolvedValue(loginResult);
    await fillAndSubmit();
    expect(post).toHaveBeenCalledWith('/v1/auth/login', {
      username: 'demo_a',
      password: 'Demo@12345',
    });
    expect(useAuthStore.getState().user?.username).toBe('demo_a');
  });

  it('登录失败：展示后端返回的明确原因，按钮恢复可用', async () => {
    vi.spyOn(api, 'post').mockRejectedValue(new BizError(40101, '用户名或密码错误', 401));
    await fillAndSubmit();
    expect(await screen.findByText('登录失败')).toBeInTheDocument();
    expect(screen.getByText('用户名或密码错误')).toBeInTheDocument();
    expect(submitButton()).toBeEnabled();
    expect(useAuthStore.getState().user).toBeNull();
  });

  it('提交期间按钮禁用（防重复提交）', async () => {
    let release: (v: LoginResult) => void = () => {};
    vi.spyOn(api, 'post').mockImplementation(
      () => new Promise<LoginResult>((resolve) => { release = resolve; }),
    );
    const user = userEvent.setup();
    renderPage();
    await user.type(screen.getByPlaceholderText('用户名或手机号'), 'demo_a');
    await user.type(screen.getByPlaceholderText('登录密码'), 'Demo@12345');
    await user.click(submitButton());
    expect(submitButton()).toBeDisabled();
    release(loginResult);
  });

  it('单维度环境变化：展示模拟手机验证码界面并完成二次验证登录', async () => {
    const challenge: LoginChallengeResult = {
      challenge_required: true,
      challenge_id: '33333333-3333-4333-8333-333333333333',
      reason: 'NEW_IP',
      masked_phone: '138****0001',
      expires_in: 300,
      mock_sms_code: '654321',
    };
    const post = vi
      .spyOn(api, 'post')
      .mockResolvedValueOnce(challenge)
      .mockResolvedValueOnce(loginResult);
    const user = await fillAndSubmit();
    expect(await screen.findByText('检测到新 IP 地址登录')).toBeInTheDocument();
    expect(screen.getByText('654321')).toBeInTheDocument();
    expect(useAuthStore.getState().user).toBeNull();

    await user.type(screen.getByPlaceholderText('请输入 6 位模拟手机验证码'), '654321');
    await user.click(screen.getByRole('button', { name: /验证并登录/ }));

    expect(post).toHaveBeenNthCalledWith(2, '/v1/auth/login/verify', {
      challenge_id: '33333333-3333-4333-8333-333333333333',
      sms_code: '654321',
    });
    expect(useAuthStore.getState().user?.username).toBe('demo_a');
  });

  it('双维度环境变化：展示账号自动冻结提示', async () => {
    vi.spyOn(api, 'post').mockRejectedValue(
      new BizError(40301, '检测到登录 IP 与设备环境同时变更，账号已自动冻结，请联系管理员解冻', 403),
    );
    await fillAndSubmit();
    expect(await screen.findByText('登录失败')).toBeInTheDocument();
    expect(
      screen.getByText('检测到登录 IP 与设备环境同时变更，账号已自动冻结，请联系管理员解冻'),
    ).toBeInTheDocument();
    expect(useAuthStore.getState().user).toBeNull();
  });
});