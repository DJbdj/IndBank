import { useCallback, useEffect, useState } from 'react';
import { App, Button, Space, Table, Tag, Typography } from 'antd';
import { ReloadOutlined } from '@ant-design/icons';
import type { TableProps } from 'antd';
import PageState from '@/components/PageState';
import { useConfirmAction } from '@/components/ConfirmAction';
import { securityApi } from '@/features/security/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { SessionItem } from '@/types/api';

/**
 * 活跃会话管理（FR-PROF-04 / U-05）：列表 + 注销其他会话（二次确认）。
 * 当前会话不可在此注销（须走退出登录，后端 likewise 拒绝）。
 * 并发上限 3：超限时后端踢最旧会话（FR-AUTH-08）。
 */
export default function SessionsPanel() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [list, setList] = useState<SessionItem[] | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const res = await securityApi.sessions();
      setList(res.list);
    } catch (e) {
      setList(null);
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const revoke = (s: SessionItem) => {
    confirm({
      title: '注销该会话？',
      content: (
        <Space orientation="vertical" size={4}>
          <span>端别：{s.endpoint === 'ADMIN' ? '管理端' : '用户端'}</span>
          <span>IP：{s.ip_address || '—'}</span>
          <span>登录时间：{formatDateTime(s.created_at)}</span>
          <Typography.Text type="secondary">注销后该设备立即失效，需重新登录。</Typography.Text>
        </Space>
      ),
      okText: '注销会话',
      onOk: async () => {
        await securityApi.revokeSession(s.public_id);
        message.success('会话已注销');
        await load();
      },
    });
  };

  const columns: TableProps<SessionItem>['columns'] = [
    {
      title: '端别',
      dataIndex: 'endpoint',
      width: 90,
      render: (v: string) => <Tag color={v === 'ADMIN' ? 'gold' : 'blue'}>{v === 'ADMIN' ? '管理端' : '用户端'}</Tag>,
    },
    { title: 'IP 地址', dataIndex: 'ip_address', width: 130, render: (v: string) => v || '—' },
    { title: '设备信息', dataIndex: 'device_info', ellipsis: true, render: (v: string) => v || '—' },
    { title: '登录时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
    { title: '最近活跃', dataIndex: 'last_active_at', width: 170, render: (v: string) => formatDateTime(v) },
    {
      title: '当前',
      dataIndex: 'is_current',
      width: 80,
      render: (v: boolean) => (v ? <Tag color="green">当前会话</Tag> : '—'),
    },
    {
      title: '操作',
      key: 'op',
      width: 100,
      render: (_, r) =>
        r.is_current ? (
          <Typography.Text type="secondary" style={{ fontSize: 12 }}>
            用退出登录
          </Typography.Text>
        ) : (
          <Button size="small" danger onClick={() => revoke(r)}>
            注销
          </Button>
        ),
    },
  ];

  return (
    <Space orientation="vertical" size={12} style={{ width: '100%' }}>
      <Space>
        <Typography.Text type="secondary">同一账号最多 3 个有效会话，超限自动注销最旧会话。</Typography.Text>
        <Button size="small" icon={<ReloadOutlined />} onClick={() => void load()}>
          刷新
        </Button>
      </Space>
      <PageState loading={loading} error={error} empty={list !== null && list.length === 0} emptyText="暂无活跃会话" onRetry={() => void load()}>
        <Table<SessionItem>
          rowKey="public_id"
          columns={columns}
          dataSource={list ?? []}
          size="medium"
          pagination={false}
          scroll={{ x: 'max-content' }}
        />
      </PageState>
    </Space>
  );
}