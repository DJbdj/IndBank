import { useCallback, useEffect, useState } from 'react';
import { Card, Space, Tabs, Tag, Typography } from 'antd';
import PageState from '@/components/PageState';
import ChangeLoginPasswordForm from '@/features/auth/components/ChangeLoginPasswordForm';
import TradePasswordForm from '@/features/auth/components/TradePasswordForm';
import LoginLogsPage from '@/features/security/pages/LoginLogsPage';
import PrivacyPanel from '@/features/security/components/PrivacyPanel';
import SessionsPanel from '@/features/security/components/SessionsPanel';
import { profileApi } from '@/features/profile/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { ProfileFull } from '@/types/api';

/**
 * 安全中心（FR-PROF-04）：登录记录 / 会话管理 / 密码管理 / 隐私授权。
 * 密码管理展示登录密码与交易密码状态（不展示任何密码值）。
 */
export default function SecurityPage() {
  const [profile, setProfile] = useState<ProfileFull | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      setProfile(await profileApi.get());
    } catch (e) {
      setProfile(null);
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const sec = profile?.security;

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          安全中心
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          登录记录、活跃会话、密码状态与隐私授权集中管理。页面不展示任何密码值。
        </Typography.Paragraph>
      </div>
      <Card size="small">
        <Tabs
          items={[
            {
              key: 'logs',
              label: '登录记录',
              children: <LoginLogsPage />,
            },
            {
              key: 'sessions',
              label: '会话管理',
              children: <SessionsPanel />,
            },
            {
              key: 'passwords',
              label: '密码管理',
              children: (
                <PageState loading={loading} error={error} onRetry={() => void load()}>
                  <Space orientation="vertical" size={24} style={{ width: '100%' }}>
                    <div>
                      <Space size={8} style={{ marginBottom: 8 }}>
                        <Typography.Title level={5} style={{ margin: 0 }}>
                          登录密码
                        </Typography.Title>
                        <Tag color="success">已设置</Tag>
                        <Typography.Text type="secondary" style={{ fontSize: 12 }}>
                          最近更新：{formatDateTime(sec?.login_password_updated_at)}
                        </Typography.Text>
                      </Space>
                      <ChangeLoginPasswordForm />
                    </div>
                    <div>
                      <Space size={8} style={{ marginBottom: 8 }}>
                        <Typography.Title level={5} style={{ margin: 0 }}>
                          交易密码
                        </Typography.Title>
                        {sec?.has_trade_password ? (
                          <Tag color="success">已设置</Tag>
                        ) : (
                          <Tag color="warning">未设置</Tag>
                        )}
                        {sec?.trade_locked_until && (
                          <Tag color="error">锁定至 {formatDateTime(sec.trade_locked_until)}</Tag>
                        )}
                      </Space>
                      <Typography.Paragraph type="secondary" style={{ fontSize: 12 }}>
                        6 位数字，独立于登录密码；转账、消费、购买、赎回等资金操作须验证。连续错误 5 次锁定 30 分钟。
                      </Typography.Paragraph>
                      <TradePasswordForm hasTrade={sec?.has_trade_password ?? false} onDone={() => void load()} />
                    </div>
                  </Space>
                </PageState>
              ),
            },
            {
              key: 'privacy',
              label: '隐私授权',
              children: <PrivacyPanel />,
            },
          ]}
        />
      </Card>
    </Space>
  );
}