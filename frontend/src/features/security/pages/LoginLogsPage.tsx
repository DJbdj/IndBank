import { useCallback, useState } from 'react';
import { Card, Select, Space, Tag, Typography } from 'antd';
import type { TableProps } from 'antd';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { securityApi } from '@/features/security/api';
import { formatDateTime } from '@/utils/format';
import type { LoginLogItem } from '@/types/api';

/**
 * 本人登录记录（B3 最小闭环的「分页查询」演示页）。
 * 数据归属由后端强制（WHERE user_id = 会话用户）；
 * 筛选条件保留在页面状态中，翻页不丢失（组件验收表第 6 项）。
 */
export default function LoginLogsPage() {
  const [result, setResult] = useState<'SUCCESS' | 'FAILED' | undefined>(undefined);

  const query = useCallback(
    (params: { page: number; size: number }) =>
      securityApi.loginLogs({ ...params, result }),
    [result],
  );

  const columns: TableProps<LoginLogItem>['columns'] = [
    {
      title: '时间',
      dataIndex: 'created_at',
      render: (v: string) => formatDateTime(v),
      width: 180,
    },
    {
      title: '尝试用户名',
      dataIndex: 'username_attempt',
      width: 140,
    },
    {
      title: '端别',
      dataIndex: 'login_type',
      width: 100,
      render: (v: string) => <Tag color={v === 'ADMIN' ? 'gold' : 'blue'}>{v === 'ADMIN' ? '管理端' : '用户端'}</Tag>,
    },
    { title: 'IP 地址', dataIndex: 'ip_address', width: 140 },
    {
      title: '设备信息',
      dataIndex: 'device_info',
      ellipsis: true,
      render: (v: string) => v || '—',
    },
    {
      title: '结果',
      dataIndex: 'result',
      width: 90,
      render: (v: string) => <StatusTag status={v} />,
    },
    {
      title: '失败原因',
      dataIndex: 'fail_reason',
      width: 160,
      render: (v: string) => v || '—',
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          登录记录
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          本人账号的登录成功 / 失败记录（保留至少 1 年）。如发现非本人操作，请立即修改密码。
        </Typography.Paragraph>
      </div>
      <Card size="small">
        <QueryTableShell<LoginLogItem>
          // 日志无对外唯一 id（D4 不暴露内部主键）；批量数据时间戳可能相同，
          // 组合 IP + 行序号保证 key 唯一，避免 React 丢行
          rowKey={(r, i) => `${r.created_at}|${r.ip_address}|${i ?? 0}`}
          columns={columns}
          query={query}
          filterKey={result ?? ''}
          emptyText="暂无登录记录"
          filters={
            <Space size={8}>
              <span>结果筛选：</span>
              <Select
                style={{ width: 140 }}
                allowClear
                placeholder="全部结果"
                value={result}
                onChange={(v) => setResult(v)}
                options={[
                  { value: 'SUCCESS', label: '成功' },
                  { value: 'FAILED', label: '失败' },
                ]}
              />
            </Space>
          }
        />
      </Card>
    </Space>
  );
}