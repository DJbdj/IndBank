import { render, screen } from '@testing-library/react';
import userEvent from '@testing-library/user-event';
import { App } from 'antd';
import { MemoryRouter } from 'react-router-dom';
import { afterEach, describe, expect, it, vi } from 'vitest';
import AdminMarketPage from '@/features/admin/pages/AdminMarketPage';
import { api } from '@/services/http';

/**
 * CP10 管理端行情页测试：「立即采集」结果分支反馈。
 * 缺陷背景：原实现 collected=false 一律提示「无新批次（同批已采集或抓取失败）」，
 * 管理员无法区分「中行未发新批」与「抓取链路故障」。后端 collectNow 增补
 * reason/reason_text/source_published_at，前端按分支给出可行动的提示。
 */
function mockGet() {
  vi.spyOn(api, 'get').mockImplementation((url: string) => {
    if (url.includes('/admin/fx/rates'))
      return Promise.resolve({
        list: [
          {
            batch_id: '42',
            source_type: 'auto_boc',
            status: 'active',
            need_confirm: false,
            quote_unit: 100,
            published_at: '2026-11-28 10:30:00',
            collected_at: '2026-11-28 19:44:04',
            remark: '自动采集（来源于中国银行）',
          },
        ],
        total: 1,
        page: 1,
        size: 20,
      });
    return Promise.resolve({ list: [], total: 0, page: 1, size: 20 });
  });
}

function renderPage() {
  return render(
    <App>
      <MemoryRouter initialEntries={['/admin/market']}>
        <AdminMarketPage />
      </MemoryRouter>
    </App>,
  );
}

describe('AdminMarketPage 立即采集（CP10 结果分支）', () => {
  afterEach(() => {
    vi.restoreAllMocks();
  });

  it('duplicate：提示源端未发新批并给出手动发布兜底指引', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockResolvedValue({
      collected: false,
      batch_id: '',
      reason: 'duplicate',
      reason_text: '源端同批已采集（中行未发布新批）',
      source_published_at: '2026-11-28 10:30:00',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /立即采集/ }));
    expect(
      await screen.findByText(/中行暂未发布新批（源端最新 2026-11-28 10:30:00 已采集）。牌价过期时可用「手动发布」兜底。/),
    ).toBeInTheDocument();
  });

  it('fetch_failed：明确报错而非「无新批次」', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockResolvedValue({
      collected: false,
      batch_id: '',
      reason: 'fetch_failed',
      reason_text: '抓取失败（源不可达或非200）',
      source_published_at: '',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /立即采集/ }));
    expect(
      await screen.findByText(/采集失败：抓取失败（源不可达或非200）/),
    ).toBeInTheDocument();
  });

  it('collected：成功提示含批次号与源端发布时间', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockResolvedValue({
      collected: true,
      batch_id: '48',
      reason: 'collected',
      reason_text: '采集成功',
      source_published_at: '2026-11-28 21:30:00',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /立即采集/ }));
    expect(
      await screen.findByText(/采集成功：批次 48（源端 2026-11-28 21:30:00）/),
    ).toBeInTheDocument();
  });

  it('need_confirm：提示波动超阈值待确认激活', async () => {
    mockGet();
    vi.spyOn(api, 'post').mockResolvedValue({
      collected: true,
      batch_id: '49',
      reason: 'need_confirm',
      reason_text: '采集成功（波动超阈值，待确认）',
      source_published_at: '2026-11-28 21:35:00',
    });
    const user = userEvent.setup();
    renderPage();
    await user.click(await screen.findByRole('button', { name: /立即采集/ }));
    expect(
      await screen.findByText(/已采集批次 49：波动超阈值，请在列表中确认激活/),
    ).toBeInTheDocument();
  });
});