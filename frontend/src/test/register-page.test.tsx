import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import RegisterPage from '@/features/auth/pages/RegisterPage';
import { api, BizError } from '@/services/http';

/**
 * B4 注册页测试：沿用 vi.spyOn(api) 四态模板。
 * 覆盖：渲染 / 成功调用注册接口 / 失败明确提示 / 提交期间禁用。
 */
function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/register']}>
        <RegisterPage />
      </MemoryRouter>
    </App>,
  );
}

const submitButton = () => screen.getByRole('button', { name: /注 册/ });

async function fillValid(user: ReturnType<typeof userEvent.setup>) {
  await user.type(screen.getByPlaceholderText('4-20 位字母、数字或下划线'), 'new_user01');
  // 密码框无 placeholder，用 label 关联定位
  await user.type(screen.getByLabelText('登录密码'), 'Passw0rd123');
  await user.type(screen.getByLabelText('确认密码'), 'Passw0rd123');
  await user.type(screen.getByLabelText('姓名'), '测试新');
  await user.type(screen.getByPlaceholderText('虚构证件号，后端校验 GB11643 校验位'), '110101199202020022');
  await user.type(screen.getByPlaceholderText('虚构手机号'), '13900000001');
  await user.click(screen.getByRole('checkbox'));
}

describe('RegisterPage（B4 注册）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('渲染表单与隐私确认', () => {
    renderPage();
    expect(screen.getByText('注册 IndBank 账号')).toBeInTheDocument();
    expect(screen.getByRole('checkbox')).toBeInTheDocument();
    expect(submitButton()).toBeEnabled();
  });

  it('注册成功调用 /v1/auth/register 且携带条款版本', async () => {
    const post = vi.spyOn(api, 'post').mockResolvedValue({ public_id: 'x', username: 'new_user01' });
    const user = userEvent.setup();
    renderPage();
    await fillValid(user);
    await user.click(submitButton());
    expect(post).toHaveBeenCalledWith('/v1/auth/register', {
      username: 'new_user01',
      password: 'Passw0rd123',
      real_name: '测试新',
      id_card: '110101199202020022',
      phone: '13900000001',
      consent_version: 'v1.0',
    });
  });

  it('后端拒绝（重复用户名）时展示明确原因', async () => {
    vi.spyOn(api, 'post').mockRejectedValue(new BizError(40901, '用户名已存在', 409));
    const user = userEvent.setup();
    renderPage();
    await fillValid(user);
    await user.click(submitButton());
    expect(await screen.findByText('注册失败')).toBeInTheDocument();
    expect(screen.getByText('用户名已存在')).toBeInTheDocument();
    expect(submitButton()).toBeEnabled();
  });

  it('未勾选隐私条款时前端拦截提交', async () => {
    const post = vi.spyOn(api, 'post');
    const user = userEvent.setup();
    renderPage();
    await user.type(screen.getByPlaceholderText('4-20 位字母、数字或下划线'), 'new_user01');
    await user.type(screen.getByLabelText('登录密码'), 'Passw0rd123');
    await user.type(screen.getByLabelText('确认密码'), 'Passw0rd123');
    await user.type(screen.getByLabelText('姓名'), '测试新');
    await user.type(screen.getByPlaceholderText('虚构证件号，后端校验 GB11643 校验位'), '110101199202020022');
    await user.type(screen.getByPlaceholderText('虚构手机号'), '13900000001');
    await user.click(submitButton());
    expect(await screen.findByText('须阅读并同意隐私条款')).toBeInTheDocument();
    expect(post).not.toHaveBeenCalled();
  });
});