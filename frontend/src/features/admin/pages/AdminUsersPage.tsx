import { useCallback, useState } from 'react';
import { App, Button, Input, Select, Space, Tag, Typography } from 'antd';
import type { TableProps } from 'antd';
import PageHeader from '@/components/PageHeader';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { adminApi } from '@/features/admin/api';
import { formatDateTime } from '@/utils/format';
import type { AdminUserItem } from '@/types/api';

/**
 * 用户管理（FR-AUTH-09/10）：查询 + 启停用 + 重置登录密码。
 * 停用自己被后端拒绝；停用立即失效该用户全部会话；
 * 重置产生一次性临时密码（仅本次弹窗展示，线下告知，审计不记录密码）。
 */
export default function AdminUsersPage() {
  const { modal, message } = App.useApp();
  const confirm = useConfirmAction();
  const [keyword, setKeyword] = useState('');
  const [status, setStatus] = useState<string | undefined>(undefined);
  const [refreshKey, setRefreshKey] = useState(0);

  const query = useCallback(
    (params: { page: number; size: number }) =>
      adminApi.users({ ...params, keyword: keyword || undefined, status }),
    // refreshKey 必须进依赖：filterKey 只负责回第 1 页，第 1 页时 setPage(1) 不触发重查
    [keyword, status, refreshKey],
  );

  const toggleStatus = (r: AdminUserItem) => {
    const target = r.status === 'ACTIVE' ? 'DISABLED' : 'ACTIVE';
    const isUnfreeze = r.status === 'LOCKED';
    const actionLabel = target === 'DISABLED' ? '停用' : isUnfreeze ? '解冻' : '启用';
    confirm({
      title: `${actionLabel}用户 ${r.username}？`,
      content: (
        <Space orientation="vertical" size={4}>
          <span>姓名：{r.real_name}</span>
          <span>手机号：{r.phone}</span>
          {target === 'DISABLED' && (
            <Typography.Text type="danger">停用后该用户全部会话立即失效，禁止登录与资金操作。</Typography.Text>
          )}
          {isUnfreeze && (
            <Typography.Text type="secondary">
              解冻后将恢复账号正常状态，并允许该用户以当前登录环境重建安全基线。
            </Typography.Text>
          )}
        </Space>
      ),
      okText: `确认${actionLabel}`,
      onOk: async () => {
        await adminApi.userStatus(r.public_id, target);
        message.success(`已${actionLabel}`);
        setRefreshKey((k) => k + 1);
      },
    });
  };

  const resetPassword = (r: AdminUserItem) => {
    confirm({
      title: `重置 ${r.username} 的登录密码？`,
      content: '将生成一次性临时密码（仅展示一次，请线下告知）；该用户全部会话失效，下次登录强制改密。',
      okText: '确认重置',
      onOk: async () => {
        const res = await adminApi.resetPassword(r.public_id);
        modal.info({
          title: '临时密码（仅本次展示）',
          width: 480,
          content: (
            <Space orientation="vertical" size={8}>
              <Typography.Text copyable={{ text: res.temporary_password }} style={{ fontSize: 18, fontFamily: 'monospace' }}>
                {res.temporary_password}
              </Typography.Text>
              <Typography.Text type="secondary">
                请线下告知用户；用户下次登录须修改密码。系统不发送短信/邮件/重置链接。
              </Typography.Text>
            </Space>
          ),
        });
        setRefreshKey((k) => k + 1);
      },
    });
  };

  const columns: TableProps<AdminUserItem>['columns'] = [
    { title: '用户名', dataIndex: 'username', width: 140 },
    { title: '姓名（脱敏）', dataIndex: 'real_name', width: 110 },
    { title: '手机号（脱敏）', dataIndex: 'phone', width: 130 },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '强制改密',
      dataIndex: 'must_change_password',
      width: 90,
      render: (v: boolean) => (v ? <Tag color="warning">待改密</Tag> : '—'),
    },
    { title: '注册时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
    {
      title: '最近登录',
      dataIndex: 'last_login_at',
      width: 170,
      render: (v: string | null) => formatDateTime(v),
    },
    {
      title: '操作',
      key: 'op',
      width: 160,
      render: (_, r) => (
        <Space size={4}>
          <Button size="small" danger={r.status === 'ACTIVE'} onClick={() => toggleStatus(r)}>
            {r.status === 'ACTIVE' ? '停用' : r.status === 'LOCKED' ? '解冻' : '启用'}
          </Button>
          <Button size="small" onClick={() => resetPassword(r)}>
            重置密码
          </Button>
        </Space>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="用户管理"
        description="启停用与密码重置均写审计；不能停用自己；敏感字段脱敏展示。"
      />
      <QueryTableShell<AdminUserItem>
        surface
        rowKey="public_id"
        columns={columns}
        query={query}
        filterKey={`${keyword}|${status ?? ''}`}
        emptyText="无匹配用户"
        filters={
          <Space size={8} wrap>
            <Input.Search
              placeholder="用户名/手机号/姓名"
              allowClear
              style={{ width: 220 }}
              onSearch={(v) => setKeyword(v.trim())}
            />
            <Select
              style={{ width: 130 }}
              allowClear
              placeholder="全部状态"
              value={status}
              onChange={(v) => setStatus(v)}
              options={[
                { value: 'ACTIVE', label: '正常' },
                { value: 'DISABLED', label: '已停用' },
                { value: 'LOCKED', label: '已冻结/锁定' },
              ]}
            />
          </Space>
        }
      />
    </Space>
  );
}