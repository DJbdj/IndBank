import { useCallback, useState } from 'react';
import { Card, Input, Select, Space, Tabs, Tag, Typography } from 'antd';
import type { TableProps } from 'antd';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { adminApi } from '@/features/admin/api';
import { formatDateTime } from '@/utils/format';
import type { AuditLogItem, LoginLogItem } from '@/types/api';

/** 全行登录日志（FR-AUTH-03 失败可查）与操作/安全事件审计（BR-GEN-07） */
export default function AdminLogsPage() {
  const [loginKeyword, setLoginKeyword] = useState('');
  const [loginResult, setLoginResult] = useState<string | undefined>();
  const [loginType, setLoginType] = useState<string | undefined>();
  const [auditKeyword, setAuditKeyword] = useState('');
  const [auditAction, setAuditAction] = useState('');
  const [auditResult, setAuditResult] = useState<string | undefined>();

  const loginQuery = useCallback(
    (p: { page: number; size: number }) =>
      adminApi.loginLogs({
        ...p,
        keyword: loginKeyword || undefined,
        result: loginResult,
        login_type: loginType,
      }),
    [loginKeyword, loginResult, loginType],
  );
  const auditQuery = useCallback(
    (p: { page: number; size: number }) =>
      adminApi.auditLogs({
        ...p,
        keyword: auditKeyword || undefined,
        action_type: auditAction || undefined,
        result: auditResult,
      }),
    [auditKeyword, auditAction, auditResult],
  );

  const loginColumns: TableProps<LoginLogItem>['columns'] = [
    { title: '时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
    { title: '尝试用户名', dataIndex: 'username_attempt', width: 140 },
    {
      title: '端别',
      dataIndex: 'login_type',
      width: 90,
      render: (v: string) => <Tag color={v === 'ADMIN' ? 'gold' : 'blue'}>{v === 'ADMIN' ? '管理端' : '用户端'}</Tag>,
    },
    { title: 'IP', dataIndex: 'ip_address', width: 130 },
    { title: '设备', dataIndex: 'device_info', ellipsis: true, render: (v: string) => v || '—' },
    { title: '结果', dataIndex: 'result', width: 80, render: (v: string) => <StatusTag status={v} /> },
    { title: '失败原因', dataIndex: 'fail_reason', width: 150, render: (v: string) => v || '—' },
  ];

  const auditColumns: TableProps<AuditLogItem>['columns'] = [
    { title: '时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
    { title: '操作者', dataIndex: 'operator_username', width: 130 },
    { title: '事件', dataIndex: 'action_type', width: 150, render: (v: string) => <Tag>{v}</Tag> },
    { title: '对象类型', dataIndex: 'object_type', width: 100 },
    { title: '对象标识', dataIndex: 'object_id', ellipsis: true, render: (v: string) => v || '—' },
    { title: '前值', dataIndex: 'before_value', width: 110, render: (v: string) => v || '—' },
    { title: '后值', dataIndex: 'after_value', width: 150, render: (v: string) => v || '—' },
    { title: '结果', dataIndex: 'result', width: 80, render: (v: string) => <StatusTag status={v} /> },
    { title: 'IP', dataIndex: 'ip_address', width: 130, render: (v: string) => v || '—' },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          日志与审计
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          全行登录日志与关键操作审计（只写不改）；不含密码/令牌/完整敏感值。
        </Typography.Paragraph>
      </div>
      <Card size="small">
        <Tabs
          items={[
            {
              key: 'login',
              label: '全行登录日志',
              children: (
                <QueryTableShell<LoginLogItem>
                  rowKey={(r, i) => `${r.created_at}|${r.username_attempt}|${r.ip_address}|${i ?? 0}`}
                  columns={loginColumns}
                  query={loginQuery}
                  filterKey={`${loginKeyword}|${loginResult ?? ''}|${loginType ?? ''}`}
                  emptyText="无匹配登录记录"
                  filters={
                    <Space size={8} wrap>
                      <Input.Search
                        placeholder="尝试用户名"
                        allowClear
                        style={{ width: 180 }}
                        onSearch={(v) => setLoginKeyword(v.trim())}
                      />
                      <Select
                        style={{ width: 120 }}
                        allowClear
                        placeholder="全部结果"
                        value={loginResult}
                        onChange={setLoginResult}
                        options={[
                          { value: 'SUCCESS', label: '成功' },
                          { value: 'FAILED', label: '失败' },
                        ]}
                      />
                      <Select
                        style={{ width: 120 }}
                        allowClear
                        placeholder="全部端别"
                        value={loginType}
                        onChange={setLoginType}
                        options={[
                          { value: 'USER', label: '用户端' },
                          { value: 'ADMIN', label: '管理端' },
                        ]}
                      />
                    </Space>
                  }
                />
              ),
            },
            {
              key: 'audit',
              label: '操作审计',
              children: (
                <QueryTableShell<AuditLogItem>
                  rowKey={(r, i) => `${r.created_at}|${r.action_type}|${r.object_id}|${i ?? 0}`}
                  columns={auditColumns}
                  query={auditQuery}
                  filterKey={`${auditKeyword}|${auditAction}|${auditResult ?? ''}`}
                  emptyText="无匹配审计记录"
                  filters={
                    <Space size={8} wrap>
                      <Input.Search
                        placeholder="操作者/对象标识"
                        allowClear
                        style={{ width: 180 }}
                        onSearch={(v) => setAuditKeyword(v.trim())}
                      />
                      <Input
                        placeholder="事件类型（如 LOGIN）"
                        allowClear
                        style={{ width: 180 }}
                        onChange={(e) => setAuditAction(e.target.value.trim())}
                      />
                      <Select
                        style={{ width: 120 }}
                        allowClear
                        placeholder="全部结果"
                        value={auditResult}
                        onChange={setAuditResult}
                        options={[
                          { value: 'SUCCESS', label: '成功' },
                          { value: 'FAILED', label: '失败' },
                        ]}
                      />
                    </Space>
                  }
                />
              ),
            },
          ]}
        />
      </Card>
    </Space>
  );
}