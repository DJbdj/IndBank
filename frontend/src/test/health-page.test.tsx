import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import HealthPage from '@/features/health/pages/HealthPage';
import { api, BizError } from '@/services/http';
import type { DbProbe } from '@/types/api';

/**
 * B0 环境自检页测试。
 * 用 vi.spyOn 替换 api.get，让四种交互状态（组件验收表第 3 项）
 * 都能在不依赖真实后端的情况下被确定性验证。
 * 这个写法是后续所有 feature 页面测试的模板。
 */
function renderPage() {
  return render(
    <MemoryRouter initialEntries={['/portal/health']}>
      <HealthPage />
    </MemoryRouter>,
  );
}

const probeButton = () => screen.getByRole('button', { name: /执行探测/ });

describe('HealthPage（B0 环境自检）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('初始渲染显示空状态 —— 验收表第 3 项', () => {
    renderPage();
    expect(screen.getByText('尚未执行探测')).toBeInTheDocument();
  });

  it('渲染页面标题、链路步骤与可用的探测按钮 —— 验收表第 1 项', () => {
    renderPage();
    expect(screen.getByRole('heading', { name: '环境自检' })).toBeInTheDocument();
    expect(screen.getByText(/浏览器/)).toBeInTheDocument();
    expect(probeButton()).toBeEnabled();
  });

  it('探测成功时展示数据库版本与服务器时间 —— 验收表第 8 项', async () => {
    const probe: DbProbe = {
      ok: 1,
      ver: '11.8.4-MariaDB',
      db: 'indbank',
      ts: '2026-11-10 09:00:00',
    };
    vi.spyOn(api, 'get').mockResolvedValue(probe);

    const user = userEvent.setup();
    renderPage();
    await user.click(probeButton());

    expect(await screen.findByText('11.8.4-MariaDB')).toBeInTheDocument();
    expect(screen.getByText('全部打通')).toBeInTheDocument();
    expect(screen.getByText('indbank')).toBeInTheDocument();
  });

  it('后端不可用时展示失败提示而非白屏 —— 验收表第 3、9 项', async () => {
    vi.spyOn(api, 'get').mockRejectedValue(new BizError(-1, '无法连接后端服务'));

    const user = userEvent.setup();
    renderPage();
    await user.click(probeButton());

    expect(await screen.findByText('探测失败')).toBeInTheDocument();
    expect(screen.getByText('无法连接后端服务')).toBeInTheDocument();
  });
});
