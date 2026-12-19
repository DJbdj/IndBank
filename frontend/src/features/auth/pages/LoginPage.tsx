import { useState } from 'react';
import { Alert, App, Button, Card, ConfigProvider, Form, Input, Space, Tag, Typography } from 'antd';
import { LockOutlined, SafetyCertificateOutlined, UserOutlined } from '@ant-design/icons';
import { useNavigate } from 'react-router-dom';
import CurrencyBadge from '@/components/CurrencyBadge';
import { useAuthStore } from '@/features/auth/store';
import { BizError } from '@/services/http';
import { adminTheme, userTheme } from '@/styles/antdTheme';
import type { Endpoint, LoginChallengeResult, SessionUser } from '@/types/api';

const CHALLENGE_REASON_LABEL: Record<LoginChallengeResult['reason'], string> = {
  NEW_IP: '检测到新 IP 地址登录',
  NEW_UA: '检测到新设备或浏览器登录',
  NEW_IP_AND_UA: '检测到登录 IP 与设备环境均发生变更',
};

/**
 * 登录页（用户端 /login 与管理端 /admin/login 共用，浅色建筑排版 + 真产品 UI 预览窗）。
 * 双端入口隔离（DF-27）：普通用户凭据不能登录管理端，后端校验。
 * 提交期间禁用按钮；失败给明确原因。
 */
export default function LoginPage({ endpoint }: { endpoint: Endpoint }) {
  const navigate = useNavigate();
  // antd v6：静态 message 不消费主题上下文，统一走 App.useApp()
  const { message } = App.useApp();
  const login = useAuthStore((s) => s.login);
  const verifyLogin = useAuthStore((s) => s.verifyLogin);
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [challenge, setChallenge] = useState<LoginChallengeResult | null>(null);
  const isAdmin = endpoint === 'ADMIN';

  const completeLogin = (user: SessionUser) => {
    message.success(`欢迎，${user.username}`);
    if (user.must_change_password) {
      navigate(isAdmin ? '/admin/password' : '/portal/password', { replace: true });
      return;
    }
    navigate(isAdmin ? '/admin/dashboard' : '/portal/accounts', { replace: true });
  };

  const onFinish = async (values: { username: string; password: string }) => {
    setSubmitting(true);
    setError(null);
    try {
      const res = await login(values.username, values.password, endpoint);
      if ('challenge_required' in res) {
        setChallenge(res);
        message.info('检测到登录环境变化，请完成模拟手机验证码校验');
        return;
      }
      completeLogin(res.user);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '登录失败，请稍后重试');
    } finally {
      setSubmitting(false);
    }
  };

  const onVerifyFinish = async (values: { sms_code: string }) => {
    if (!challenge) return;
    setSubmitting(true);
    setError(null);
    try {
      const user = await verifyLogin(challenge.challenge_id, values.sms_code.trim(), endpoint);
      completeLogin(user);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '验证码校验失败，请重试');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <ConfigProvider theme={isAdmin ? adminTheme : userTheme}>
      <div className={isAdmin ? 'indbank-auth indbank-admin-auth' : 'indbank-auth'}>
        <section className="indbank-auth-art" aria-label="IndBank 产品概览">
          <div className="indbank-brand" style={{ padding: 0, cursor: 'default' }}>
            <span className="indbank-brand-mark" aria-hidden="true">
              <svg width="18" height="18" viewBox="0 0 24 24" fill="none">
                <path d="M5.5 19L10.4 5h5.1l-2.3 6.5h6.1l-1.3 3.7h-6.1L10.6 19H5.5Z" fill="currentColor" />
              </svg>
            </span>
            <div>
              <div className="indbank-brand-title">
                {isAdmin ? 'IndBank Admin' : 'IndBank'}
              </div>
              <span className="indbank-brand-sub">
                {isAdmin ? '银行工作人员运营后台' : '个人网上银行'}
              </span>
            </div>
          </div>

          {isAdmin ? (
            <>
              <div>
                <h1>
                  后台运营与风控审核
                  <span className="ib-muted-half">双端会话隔离，全量审批与参数变更留痕。</span>
                </h1>
                <p style={{ marginTop: 14 }}>
                  普通用户凭据禁止登录管理端。开户、解挂解冻、销户、信用卡授信、实名与钱包地址变更统一归口审核队列，账务流水保持只读不可篡改。
                </p>
              </div>
              <div className="indbank-auth-preview">
                <div className="indbank-auth-preview-bar">
                  <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>后台权限与合规边界</span>
                  <span>仅限授权工作人员</span>
                </div>
                <div className="indbank-auth-preview-body">
                  <div className="indbank-auth-preview-row">
                    <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>集中审批覆盖</span>
                    <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>开户 · 解挂解冻 · 销户 · 信用卡 · 实名 · 钱包</span>
                  </div>
                  <div className="indbank-auth-preview-row">
                    <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>账务只读红线</span>
                    <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>严禁直接改余额或物理删除流水</span>
                  </div>
                  <div className="indbank-auth-preview-row">
                    <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>会话与审计隔离</span>
                    <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>独立管理端会话 · 全量操作留痕</span>
                  </div>
                </div>
              </div>
            </>
          ) : (
            <>
              <div>
                <h1>
                  多币种活期与外汇管理
                  <span className="ib-muted-half">账户余额、结购汇与账单还款在同一工作台完成。</span>
                </h1>
                <p style={{ marginTop: 14 }}>
                  登录后可查看本人名下多币种活期账户、办理行内转账与结购汇，并管理借记卡与信用卡账单。未登录状态下不展示任何个人账务信息。
                </p>
              </div>
              <div className="indbank-auth-preview">
                <div className="indbank-auth-preview-bar">
                  <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>系统开放活期币种与服务规则</span>
                  <span>公开业务说明</span>
                </div>
                <div className="indbank-auth-preview-body">
                  <div style={{ display: 'grid', gridTemplateColumns: 'repeat(3, minmax(0, 1fr))', gap: 8 }}>
                    {(['CNY', 'USD', 'EUR', 'JPY', 'GBP', 'HKD'] as const).map((ccy) => (
                      <div
                        key={ccy}
                        style={{
                          padding: '9px 12px',
                          border: '1px solid transparent',
                          borderRadius: 12,
                          background: 'var(--ib-neutral)',
                        }}
                      >
                        <CurrencyBadge code={ccy} showName size={20} />
                      </div>
                    ))}
                  </div>
                  <div className="indbank-auth-preview-row">
                    <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>费率与清算口径</span>
                    <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>行内转账与结购汇 0 手续费 · 实时入账</span>
                  </div>
                  <div className="indbank-auth-preview-row">
                    <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>外汇牌价来源</span>
                    <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>中国银行当日发布牌价 · 60 秒锁价校验</span>
                  </div>
                  <div className="indbank-auth-preview-row">
                    <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>资金安全核验</span>
                    <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>动账须 6 位交易密码与二次确认</span>
                  </div>
                </div>
              </div>
            </>
          )}
        </section>

        <main className="indbank-auth-panel">
          <Card className="indbank-auth-card">
            <Space orientation="vertical" size={16} style={{ width: '100%' }}>
              <div style={{ display: 'flex', alignItems: 'center', justifyContent: 'space-between' }}>
                <Tag
                  style={{
                    background: isAdmin ? '#163300' : '#9fe870',
                    color: isAdmin ? '#9fe870' : '#163300',
                    border: 0,
                    fontWeight: 700,
                    paddingInline: 12,
                    paddingBlock: 2,
                    margin: 0,
                  }}
                >
                  {isAdmin ? '银行工作人员入口' : '个人用户入口'}
                </Tag>
                <Typography.Link
                  style={{ fontSize: 12, fontWeight: 500 }}
                  onClick={() => navigate(isAdmin ? '/login' : '/admin/login')}
                >
                  {isAdmin ? '← 个人用户入口' : '前往管理端登录'}
                </Typography.Link>
              </div>

              <div>
                <Typography.Title level={3} style={{ margin: 0, fontWeight: 600, letterSpacing: '-.02em' }}>
                  IndBank {isAdmin ? '管理后台' : '个人网上银行'}
                </Typography.Title>
                <Typography.Text type="secondary" style={{ fontSize: 13 }}>
                  {isAdmin ? '银行工作人员入口' : '个人用户入口'} · 演示系统，不涉及真实资金
                </Typography.Text>
              </div>

              {error && (
                <div className="indbank-alert-shake">
                  <Alert type="error" showIcon title="登录失败" description={error} />
                </div>
              )}

              {challenge ? (
                <Space orientation="vertical" size={14} style={{ width: '100%' }}>
                  <Alert
                    type="warning"
                    showIcon
                    title={CHALLENGE_REASON_LABEL[challenge.reason]}
                    description={`已向绑定手机 ${challenge.masked_phone} 发送模拟 6 位验证码，${Math.floor(challenge.expires_in / 60)} 分钟内有效。`}
                  />
                  {challenge.mock_sms_code && (
                    <div
                      style={{
                        background: 'var(--ib-neutral)',
                        borderRadius: 12,
                        padding: '10px 14px',
                        fontSize: 13,
                        color: 'var(--ib-ink)',
                      }}
                    >
                      模拟手机短信：您的登录验证码为{' '}
                      <Typography.Text strong copyable={{ text: challenge.mock_sms_code }} style={{ fontFamily: 'monospace', fontSize: 15 }}>
                        {challenge.mock_sms_code}
                      </Typography.Text>
                    </div>
                  )}
                  <Form
                    layout="vertical"
                    onFinish={onVerifyFinish}
                    disabled={submitting}
                    initialValues={{ sms_code: '' }}
                  >
                    <Form.Item
                      name="sms_code"
                      label="手机验证码"
                      rules={[
                        { required: true, message: '请输入 6 位手机验证码' },
                        { pattern: /^\d{6}$/, message: '请输入 6 位数字验证码' },
                      ]}
                    >
                      <Input
                        prefix={<SafetyCertificateOutlined />}
                        placeholder="请输入 6 位模拟手机验证码"
                        maxLength={6}
                        autoComplete="one-time-code"
                      />
                    </Form.Item>
                    <Space orientation="vertical" size={8} style={{ width: '100%' }}>
                      <Button type="primary" htmlType="submit" block size="large" loading={submitting}>
                        验证并登录
                      </Button>
                      <Button
                        block
                        disabled={submitting}
                        onClick={() => {
                          setChallenge(null);
                          setError(null);
                        }}
                      >
                        返回重新登录
                      </Button>
                    </Space>
                  </Form>
                </Space>
              ) : (
                <Form
                  layout="vertical"
                  onFinish={onFinish}
                  disabled={submitting}
                  initialValues={{ username: '', password: '' }}
                >
                  <Form.Item
                    name="username"
                    label="用户名 / 手机号"
                    rules={[{ required: true, message: '请输入用户名或手机号' }]}
                  >
                    <Input prefix={<UserOutlined />} placeholder="用户名或手机号" autoComplete="username" />
                  </Form.Item>
                  <Form.Item
                    name="password"
                    label="登录密码"
                    rules={[{ required: true, message: '请输入登录密码' }]}
                  >
                    <Input.Password
                      prefix={<LockOutlined />}
                      placeholder="登录密码"
                      autoComplete="current-password"
                    />
                  </Form.Item>
                  <Button type="primary" htmlType="submit" block size="large" loading={submitting}>
                    登 录
                  </Button>
                </Form>
              )}

              <div
                style={{
                  background: 'var(--ib-neutral)',
                  borderRadius: 12,
                  padding: '10px 14px',
                  fontSize: 12.5,
                  color: 'var(--ib-ink-2)',
                }}
              >
                演示账号：{isAdmin ? 'admin / Admin@12345（首登须改密）' : 'demo_a 或 demo_b / Demo@12345'}
              </div>

              {!isAdmin && (
                <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
                  <Typography.Link style={{ fontSize: 12, fontWeight: 500 }} onClick={() => navigate('/register')}>
                    没有账号？立即注册
                  </Typography.Link>
                  <Typography.Text type="secondary" style={{ fontSize: 12 }}>
                    连续失败 5 次锁定 15 分钟
                  </Typography.Text>
                </div>
              )}
            </Space>
          </Card>
        </main>
      </div>
    </ConfigProvider>
  );
}
