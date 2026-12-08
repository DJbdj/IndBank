import { useState } from 'react';
import { Alert, App, Button, Card, Checkbox, Form, Input, Space, Tag, Typography } from 'antd';
import { useNavigate } from 'react-router-dom';
import { authApi } from '@/features/auth/api';
import { BizError } from '@/services/http';

/** 演示版隐私条款文本（与后端 PrivacyController 常量同源；guest 可读） */
const POLICY_TEXT =
  'IndBank 演示系统隐私与授权说明（v1.0）：\n' +
  '1. 采集范围：注册与业务办理所需的用户名、姓名、身份证号、手机号及交易记录；身份证号加密存储，页面与日志仅展示脱敏值。\n' +
  '2. 使用目的：仅用于本课程设计演示系统的身份认证、业务办理与安全审计，不涉及真实资金，不向任何第三方提供。\n' +
  '3. 保留期限：登录与审计记录保留至少 1 年；会话过期后按清理任务物理清除；已发生的资金交易记录永久保留（冲正处理，不物理删除）。\n' +
  '4. 您的权利：可查看本人资料与确认历史；非关键资料可自行修改；实名信息变更须提交审核。演示数据均为虚构。';

const POLICY_VERSION = 'v1.0';

/**
 * 注册页（FR-AUTH-01）：用户名/密码/姓名/身份证/手机号 + 隐私确认。
 * 校验位/强度/唯一性由后端权威校验；前端做格式预校验提升体验。
 * 注册成功不自动登录、不自动开户 → 跳登录页。
 */
export default function RegisterPage() {
  const navigate = useNavigate();
  const { message, modal } = App.useApp();
  const [submitting, setSubmitting] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const onFinish = async (values: {
    username: string;
    password: string;
    confirm: string;
    real_name: string;
    id_card: string;
    phone: string;
    consent: boolean;
  }) => {
    setSubmitting(true);
    setError(null);
    try {
      await authApi.register({
        username: values.username,
        password: values.password,
        real_name: values.real_name,
        id_card: values.id_card,
        phone: values.phone,
        consent_version: POLICY_VERSION,
      });
      message.success('注册成功，请登录');
      navigate('/login', { replace: true });
    } catch (e) {
      setError(e instanceof BizError ? e.message : '注册失败，请稍后重试');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <div className="indbank-auth">
      <section className="indbank-auth-art" aria-label="注册流程说明">
        <div className="indbank-brand" style={{ padding: 0, cursor: 'default' }}>
          <span className="indbank-brand-mark" aria-hidden="true">
            <svg width="18" height="18" viewBox="0 0 24 24" fill="none">
              <path d="M5.5 19L10.4 5h5.1l-2.3 6.5h6.1l-1.3 3.7h-6.1L10.6 19H5.5Z" fill="currentColor" />
            </svg>
          </span>
          <div>
            <div className="indbank-brand-title">IndBank</div>
            <span className="indbank-brand-sub">个人网上银行 · 新用户注册</span>
          </div>
        </div>
        <div>
          <h1>
            开立数字银行通行证
            <span className="ib-muted-half">注册完成后按需选择币种提交开户申请。</span>
          </h1>
          <p style={{ marginTop: 14 }}>
            注册仅创建个人网银登录身份，不会自动开立资金账户。登录后可在「开户申请」选择所需币种并提交审核，通过后自动生成唯一账号与关联借记卡。
          </p>
        </div>
        <div className="indbank-auth-preview" aria-hidden="true">
          <div className="indbank-auth-preview-bar">
            <span style={{ fontWeight: 600, color: 'var(--ib-ink)' }}>开户办理路径</span>
            <span>证件信息 AES-GCM 密文存储</span>
          </div>
          <div className="indbank-auth-preview-body">
            <div className="indbank-auth-preview-row">
              <span style={{ fontWeight: 600 }}>1. 实名通行证注册</span>
              <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>密码 Argon2id 哈希存储</span>
            </div>
            <div className="indbank-auth-preview-row">
              <span style={{ fontWeight: 600 }}>2. 提交币种开户申请</span>
              <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>支持 CNY / USD / EUR / JPY / GBP / HKD</span>
            </div>
            <div className="indbank-auth-preview-row">
              <span style={{ fontWeight: 600 }}>3. 审核通过自动发卡</span>
              <span style={{ fontSize: 12, color: 'var(--ib-ink-3)' }}>配发 16 位账号与 19 位借记卡</span>
            </div>
          </div>
        </div>
      </section>

      <main className="indbank-auth-panel">
        <Card className="indbank-auth-card" style={{ maxWidth: 468 }}>
          <Space orientation="vertical" size={14} style={{ width: '100%' }}>
            <div style={{ display: 'flex', justifyContent: 'space-between', alignItems: 'center' }}>
              <Tag
                style={{
                  background: '#9fe870',
                  color: '#163300',
                  border: 0,
                  fontWeight: 700,
                  paddingInline: 12,
                  paddingBlock: 2,
                  margin: 0,
                }}
              >
                新用户注册
              </Tag>
              <Typography.Link style={{ fontSize: 12, fontWeight: 500 }} onClick={() => navigate('/login')}>
                已有账号？前往登录
              </Typography.Link>
            </div>

            <div>
              <Typography.Title level={3} style={{ margin: 0 }}>
                注册 IndBank 账号
              </Typography.Title>
              <Typography.Text type="secondary">演示系统 · 请使用虚构身份信息</Typography.Text>
            </div>

            {error && (
              <div className="indbank-alert-shake">
                <Alert type="error" showIcon title="注册失败" description={error} />
              </div>
            )}

            <Form layout="vertical" onFinish={onFinish} disabled={submitting}>
              <Form.Item
                name="username"
                label="用户名"
                rules={[
                  { required: true, message: '请输入用户名' },
                  { pattern: /^[A-Za-z0-9_]{4,20}$/, message: '4-20 位字母、数字或下划线' },
                ]}
              >
                <Input placeholder="4-20 位字母、数字或下划线" autoComplete="username" />
              </Form.Item>
              <Form.Item
                name="password"
                label="登录密码"
                rules={[
                  { required: true, message: '请输入登录密码' },
                  {
                    validator: (_, v: string) =>
                      !v || (v.length >= 8 && v.length <= 20 && /[A-Za-z]/.test(v) && /\d/.test(v))
                        ? Promise.resolve()
                        : Promise.reject(new Error('须为 8-20 位且同时包含字母与数字')),
                  },
                ]}
              >
                <Input.Password autoComplete="new-password" />
              </Form.Item>
              <Form.Item
                name="confirm"
                label="确认密码"
                dependencies={['password']}
                rules={[
                  { required: true, message: '请再次输入密码' },
                  ({ getFieldValue }) => ({
                    validator: (_, v) =>
                      !v || v === getFieldValue('password')
                        ? Promise.resolve()
                        : Promise.reject(new Error('两次输入的密码不一致')),
                  }),
                ]}
              >
                <Input.Password autoComplete="new-password" />
              </Form.Item>
              <Form.Item name="real_name" label="姓名" rules={[{ required: true, message: '请输入姓名' }]}>
                <Input placeholder="虚构姓名" />
              </Form.Item>
              <Form.Item
                name="id_card"
                label="身份证号"
                rules={[
                  { required: true, message: '请输入身份证号' },
                  { pattern: /^\d{17}[\dXx]$/, message: '18 位身份证号（末位可为 X）' },
                ]}
              >
                <Input placeholder="虚构证件号，后端校验 GB11643 校验位" maxLength={18} />
              </Form.Item>
              <Form.Item
                name="phone"
                label="手机号"
                rules={[
                  { required: true, message: '请输入手机号' },
                  { pattern: /^1[3-9]\d{9}$/, message: '11 位手机号，1[3-9] 开头' },
                ]}
              >
                <Input placeholder="虚构手机号" maxLength={11} />
              </Form.Item>
              <Form.Item
                name="consent"
                valuePropName="checked"
                rules={[
                  {
                    validator: (_, v) =>
                      v ? Promise.resolve() : Promise.reject(new Error('须阅读并同意隐私条款')),
                  },
                ]}
              >
                <Checkbox>
                  我已阅读并同意{' '}
                  <Typography.Link
                    onClick={(e) => {
                      e.preventDefault();
                      modal.info({
                        title: `隐私与授权说明（${POLICY_VERSION}）`,
                        content: <Typography.Paragraph style={{ whiteSpace: 'pre-line' }}>{POLICY_TEXT}</Typography.Paragraph>,
                        width: 560,
                      });
                    }}
                  >
                    《隐私与授权说明》
                  </Typography.Link>
                </Checkbox>
              </Form.Item>
              <Button type="primary" htmlType="submit" block size="large" loading={submitting}>
                注 册
              </Button>
            </Form>
          </Space>
        </Card>
      </main>
    </div>
  );
}
