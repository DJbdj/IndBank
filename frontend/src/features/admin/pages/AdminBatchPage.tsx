import { useCallback, useState } from 'react';
import { App, Button, DatePicker, Form, Modal, Select, Space, Tag, Typography } from 'antd';
import type { Dayjs } from 'dayjs';
import type { TableProps } from 'antd';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { batchApi, JOB_TYPE_LABEL } from '@/features/admin/batchApi';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { BatchJobItem, BatchJobLogItem } from '@/types/api';

/** 可触发类型（与后端 jobSpecs 开放项一致；采集类 C4/C5 开放） */
const RUNNABLE = ['DEPOSIT_MATURITY', 'DEMAND_INTEREST', 'WEALTH_MATURITY', 'CREDIT_BILL', 'IDEM_CLEANUP'];

/**
 * 批量任务（CP2 杠杆组件）：管理员指定业务日期触发；
 * 同类型同日期防重复（SUCCESS 拒绝；FAILED/PARTIAL 重试 ≤3，对象级幂等跳过）。
 */
export default function AdminBatchPage() {
  const { message, modal } = App.useApp();
  const [jobType, setJobType] = useState<string | undefined>();
  const [status, setStatus] = useState<string | undefined>();
  const [refreshKey, setRefreshKey] = useState(0);
  const [runOpen, setRunOpen] = useState(false);
  const [runType, setRunType] = useState('DEPOSIT_MATURITY');
  const [bizDate, setBizDate] = useState<Dayjs | null>(null);
  const [acting, setActing] = useState(false);
  const [logsFor, setLogsFor] = useState<BatchJobItem | null>(null);
  const [logResult, setLogResult] = useState<string | undefined>();

  const query = useCallback(
    (p: { page: number; size: number }) => batchApi.list({ ...p, job_type: jobType, status }),
    [jobType, status, refreshKey],
  );

  const logsQuery = useCallback(
    (p: { page: number; size: number }) =>
      logsFor
        ? batchApi.logs(logsFor.public_id, { ...p, result: logResult })
        : Promise.resolve({ list: [] as BatchJobLogItem[], total: 0, page: 1, size: 20 }),
    [logsFor, logResult],
  );

  const submitRun = () => {
    if (!bizDate) return message.warning('请选择业务日期');
    const date = bizDate.format('YYYY-MM-DD');
    modal.confirm({
      title: `触发「${JOB_TYPE_LABEL[runType]}」？`,
      content: `业务日期 ${date}。同类型同日期已成功执行将被拒绝；失败任务可重试（对象级幂等跳过已处理项）。`,
      okText: '确认触发',
      onOk: async () => {
        setActing(true);
        try {
          const r = await batchApi.run(runType, date);
          message.success(
            `执行完成：${r.status}（成功 ${r.success_count} / 失败 ${r.fail_count} / 跳过 ${r.skipped_count}）`,
          );
          setRunOpen(false);
          setRefreshKey((k) => k + 1);
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '触发失败');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const columns: TableProps<BatchJobItem>['columns'] = [
    { title: '任务号', dataIndex: 'job_no', width: 190 },
    {
      title: '类型',
      dataIndex: 'job_type',
      width: 160,
      render: (v: string) => JOB_TYPE_LABEL[v] ?? v,
    },
    { title: '业务日期', dataIndex: 'biz_date', width: 110 },
    { title: '状态', dataIndex: 'status', width: 100, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '成功/失败/总数',
      key: 'counts',
      width: 130,
      render: (_, r) => (
        <span>
          <Tag color="success">{r.success_count}</Tag>
          <Tag color={r.fail_count > 0 ? 'error' : 'default'}>{r.fail_count}</Tag>
          <Tag>{r.total_count}</Tag>
        </span>
      ),
    },
    { title: '重试', dataIndex: 'retry_count', width: 60 },
    { title: '开始时间', dataIndex: 'started_at', width: 170, render: (v: string) => formatDateTime(v) },
    { title: '完成时间', dataIndex: 'finished_at', width: 170, render: (v: string | null) => formatDateTime(v) },
    {
      title: '操作',
      key: 'op',
      width: 90,
      render: (_, r) => (
        <Button size="small" onClick={() => { setLogsFor(r); setLogResult(undefined); }}>
          明细
        </Button>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          批量任务
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          管理员指定业务日期触发到期结息/季度结息/理财兑付/信用卡出账/幂等清理；防重复执行 + 对象级幂等。
        </Typography.Paragraph>
      </div>
      <QueryTableShell<BatchJobItem>
        rowKey="public_id"
        columns={columns}
        query={query}
        filterKey={`${jobType ?? ''}|${status ?? ''}`}
        emptyText="暂无批量任务"
        filters={
          <Space size={8} wrap>
            <Select
              style={{ width: 190 }}
              allowClear
              placeholder="全部类型"
              value={jobType}
              onChange={setJobType}
              options={Object.entries(JOB_TYPE_LABEL).map(([value, label]) => ({ value, label }))}
            />
            <Select
              style={{ width: 130 }}
              allowClear
              placeholder="全部状态"
              value={status}
              onChange={setStatus}
              options={[
                { value: 'RUNNING', label: '执行中' },
                { value: 'SUCCESS', label: '成功' },
                { value: 'FAILED', label: '失败' },
                { value: 'PARTIAL', label: '部分成功' },
              ]}
            />
          </Space>
        }
        toolbar={
          <Button type="primary" onClick={() => { setRunOpen(true); setBizDate(null); }}>
            触发任务
          </Button>
        }
      />

      <Modal
        title="触发批量任务"
        open={runOpen}
        onCancel={() => setRunOpen(false)}
        onOk={submitRun}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="任务类型" required>
            <Select
              value={runType}
              onChange={setRunType}
              options={RUNNABLE.map((t) => ({ value: t, label: JOB_TYPE_LABEL[t] }))}
            />
          </Form.Item>
          <Form.Item label="业务日期（不得晚于今天）" required>
            <DatePicker style={{ width: '100%' }} value={bizDate} onChange={setBizDate} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title={`执行明细 ${logsFor?.job_no ?? ''}`}
        open={logsFor !== null}
        onCancel={() => setLogsFor(null)}
        footer={<Button onClick={() => setLogsFor(null)}>关闭</Button>}
        width={720}
        destroyOnHidden
      >
        <QueryTableShell<BatchJobLogItem>
          rowKey={(r) => `${r.object_type}-${r.object_id}`}
          columns={[
            { title: '对象类型', dataIndex: 'object_type', width: 110 },
            { title: '对象 ID', dataIndex: 'object_id', width: 100 },
            { title: '结果', dataIndex: 'result', width: 90, render: (v: string) => <StatusTag status={v} /> },
            { title: '说明', dataIndex: 'message', ellipsis: true },
            { title: '时间', dataIndex: 'created_at', width: 170, render: (v: string) => formatDateTime(v) },
          ]}
          query={logsQuery}
          filterKey={logResult ?? ''}
          emptyText="暂无执行明细"
          filters={
            <Select
              style={{ width: 130 }}
              allowClear
              placeholder="全部结果"
              value={logResult}
              onChange={setLogResult}
              options={[
                { value: 'SUCCESS', label: '成功' },
                { value: 'FAILED', label: '失败' },
                { value: 'SKIPPED', label: '跳过' },
              ]}
            />
          }
        />
      </Modal>
    </Space>
  );
}