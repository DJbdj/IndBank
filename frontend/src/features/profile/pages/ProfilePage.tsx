import { useCallback, useEffect, useState } from 'react';
import { App, Button, Card, Descriptions, Form, Input, Modal, Space, Tag, Typography } from 'antd';
import PageState from '@/components/PageState';
import { profileApi } from '@/features/profile/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { ProfileFull } from '@/types/api';

/**
 * 个人资料（FR-PROF-01/02/03）。
 * 姓名/身份证不可直接修改；手机号修改需登录密码验证（后端留痕）；
 * 实名变更提交申请走审核（P2），通过前保留原信息。
 */
export default function ProfilePage() {
  const { message } = App.useApp();
  const [profile, setProfile] = useState<ProfileFull | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [editOpen, setEditOpen] = useState(false);
  const [realnameOpen, setRealnameOpen] = useState(false);
  const [submitting, setSubmitting] = useState(false);
  const [editForm] = Form.useForm();
  const [realnameForm] = Form.useForm();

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

  const openEdit = () => {
    editForm.setFieldsValue({
      email: profile?.email ?? '',
      address: profile?.address ?? '',
      occupation: profile?.occupation ?? '',
      phone: '',
      login_password: '',
    });
    setEditOpen(true);
  };

  const onEdit = async () => {
    const values = await editForm.validateFields();
    setSubmitting(true);
    try {
      const body: Parameters<typeof profileApi.put>[0] = {
        email: values.email || undefined,
        address: values.address || undefined,
        occupation: values.occupation || undefined,
      };
      if (values.phone) {
        body.phone = values.phone;
        body.login_password = values.login_password;
      }
      const res = await profileApi.put(body);
      message.success(res.phone_changed ? '资料已更新，手机号变更已留痕' : '资料已更新');
      setEditOpen(false);
      await load();
    } catch (e) {
      if (e instanceof BizError) message.error(e.message);
    } finally {
      setSubmitting(false);
    }
  };

  const onRealname = async () => {
    const values = await realnameForm.validateFields();
    setSubmitting(true);
    try {
      await profileApi.realnameChange(values);
      message.success('实名变更申请已提交，审核通过前保留原信息');
      setRealnameOpen(false);
      realnameForm.resetFields();
      await load();
    } catch (e) {
      if (e instanceof BizError) message.error(e.message);
    } finally {
      setSubmitting(false);
    }
  };

  const descItems = profile
    ? [
        { key: 'username', label: '用户名', children: profile.username },
        { key: 'real_name', label: '姓名（脱敏）', children: profile.real_name },
        {
          key: 'id_card',
          label: '身份证号（脱敏）',
          children: profile.id_card ?? '—（演示种子为占位密文，注册账号可见脱敏值）',
        },
        { key: 'phone', label: '手机号（脱敏）', children: profile.phone },
        { key: 'email', label: '邮箱', children: profile.email || '—' },
        { key: 'address', label: '地址', children: profile.address || '—' },
        { key: 'occupation', label: '职业', children: profile.occupation || '—' },
        { key: 'created_at', label: '注册时间', children: formatDateTime(profile.created_at) },
        { key: 'last_login', label: '最近登录', children: formatDateTime(profile.last_login_at) },
        {
          key: 'realname_status',
          label: '实名状态',
          children:
            profile.realname_status === 'CHANGE_PENDING' ? (
              <Tag color="gold">变更审核中</Tag>
            ) : (
              <Tag color="success">已实名</Tag>
            ),
        },
      ]
    : [];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          个人资料
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          仅本人可见；敏感字段脱敏展示。姓名与身份证须走实名变更审核。
        </Typography.Paragraph>
      </div>
      <PageState loading={loading} error={error} onRetry={() => void load()}>
        <Card
          size="small"
          extra={
            <Space>
              <Button size="small" onClick={openEdit}>
                修改资料
              </Button>
              <Button
                size="small"
                onClick={() => setRealnameOpen(true)}
                disabled={profile?.realname_status === 'CHANGE_PENDING'}
              >
                实名变更申请
              </Button>
            </Space>
          }
        >
          <Descriptions bordered size="small" column={1} styles={{ label: { width: 180 } }} items={descItems} />
        </Card>
      </PageState>

      <Modal
        title="修改个人资料"
        open={editOpen}
        onCancel={() => setEditOpen(false)}
        onOk={() => void onEdit()}
        confirmLoading={submitting}
        okText="保存"
        destroyOnHidden
      >
        <Form form={editForm} layout="vertical">
          <Form.Item name="email" label="邮箱" rules={[{ type: 'email', message: '邮箱格式不正确' }]}>
            <Input />
          </Form.Item>
          <Form.Item name="address" label="地址" rules={[{ max: 128, message: '不超过 128 字' }]}>
            <Input />
          </Form.Item>
          <Form.Item name="occupation" label="职业" rules={[{ max: 32, message: '不超过 32 字' }]}>
            <Input />
          </Form.Item>
          <Form.Item
            name="phone"
            label="新手机号（留空则不修改）"
            rules={[{ pattern: /^1[3-9]\d{9}$/, message: '11 位手机号，1[3-9] 开头' }]}
          >
            <Input maxLength={11} />
          </Form.Item>
          <Form.Item
            name="login_password"
            label="登录密码（修改手机号时必填）"
            dependencies={['phone']}
            rules={[
              ({ getFieldValue }) => ({
                validator: (_, v) =>
                  !getFieldValue('phone') || v
                    ? Promise.resolve()
                    : Promise.reject(new Error('修改手机号须验证登录密码')),
              }),
            ]}
          >
            <Input.Password autoComplete="current-password" />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title="实名信息变更申请（审核通过前保留原信息）"
        open={realnameOpen}
        onCancel={() => setRealnameOpen(false)}
        onOk={() => void onRealname()}
        confirmLoading={submitting}
        okText="提交申请"
        destroyOnHidden
      >
        <Form form={realnameForm} layout="vertical">
          <Form.Item name="new_real_name" label="新姓名" rules={[{ required: true, message: '请输入新姓名' }]}>
            <Input />
          </Form.Item>
          <Form.Item
            name="new_id_card"
            label="新身份证号"
            rules={[
              { required: true, message: '请输入新身份证号' },
              { pattern: /^\d{17}[\dXx]$/, message: '18 位身份证号' },
            ]}
          >
            <Input maxLength={18} />
          </Form.Item>
          <Form.Item name="reason" label="变更原因" rules={[{ required: true, max: 128, message: '必填，不超过 128 字' }]}>
            <Input.TextArea rows={2} />
          </Form.Item>
          <Form.Item
            name="proof_description"
            label="证明材料描述"
            rules={[{ required: true, max: 128, message: '必填，不超过 128 字' }]}
          >
            <Input.TextArea rows={2} placeholder="如：户口簿变更页照片编号（演示无需真实材料）" />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}