import { useCallback, useState } from 'react';
import { App, Button, Descriptions, Input, Modal, Select, Space, Tag, Typography } from 'antd';
import type { TableProps } from 'antd';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { approvalsApi } from '@/features/approvals/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { ApprovalDetail, ApprovalItem } from '@/types/api';

const BIZ_LABEL: Record<string, string> = {
  ACCOUNT_OPEN: '开户',
  UNLOSS: '解挂',
  UNFREEZE: '解冻',
  CLOSE_ACCOUNT: '销户',
  CREDIT_CARD: '信用卡',
  REAL_NAME_CHANGE: '实名变更',
  WALLET_CHANGE: '钱包地址',
};

/**
 * 审核工作台（B5 通用审核框架）：列表筛选 + 详情 + 通过/驳回（理由必填）。
 * 重复审核后端拒绝；审核期间业务对象保持原状态。
 */
export default function ReviewWorkbenchPage() {
  const { message, modal } = App.useApp();
  const [bizType, setBizType] = useState<string | undefined>();
  const [result, setResult] = useState<string | undefined>('PENDING');
  const [refreshKey, setRefreshKey] = useState(0);
  const [detail, setDetail] = useState<ApprovalDetail | null>(null);
  const [detailOpen, setDetailOpen] = useState(false);
  const [reason, setReason] = useState('');
  const [approvedLimit, setApprovedLimit] = useState('');
  const [acting, setActing] = useState(false);

  const query = useCallback(
    (p: { page: number; size: number }) =>
      approvalsApi.list({ ...p, biz_type: bizType, result }),
    // refreshKey 必须进依赖：filterKey 只负责回第 1 页，第 1 页时 setPage(1) 不触发重查
    [bizType, result, refreshKey],
  );

  const openDetail = async (r: ApprovalItem) => {
    try {
      const d = await approvalsApi.detail(r.public_id);
      setDetail(d);
      setReason('');
      setApprovedLimit('');
      setDetailOpen(true);
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '加载详情失败');
    }
  };

  const act = (approve: boolean) => {
    if (!detail) return;
    if (!approve && !reason.trim()) {
      message.warning('驳回必须填写理由');
      return;
    }
    const isCredit = detail.biz_type === 'CREDIT_CARD';
    if (approve && isCredit && !/^\d{1,16}(\.\d{1,2})?$/.test(approvedLimit)) {
      message.warning('信用卡通过须填写审批额度（5000–50000，最多两位小数）');
      return;
    }
    modal.confirm({
      title: approve ? `通过「${BIZ_LABEL[detail.biz_type] ?? detail.biz_type}」申请？` : '驳回该申请？',
      content: approve
        ? isCredit
          ? `审批额度 ${approvedLimit} 元；通过后立即建卡（每人限一张正常卡）。`
          : detail.biz_type === 'WALLET_CHANGE'
            ? '通过后钱包立即创建/地址变更生效（仅公开地址，不涉及私钥）。'
            : '通过后业务动作立即生效（开户建户建卡/解挂解冻恢复/销户关闭/实名更新）。'
        : `驳回理由：${reason}`,
      okText: approve ? '确认通过' : '确认驳回',
      okButtonProps: { danger: !approve },
      onOk: async () => {
        setActing(true);
        try {
          if (approve)
            await approvalsApi.approve(
              detail.public_id,
              reason || undefined,
              isCredit ? approvedLimit : undefined,
            );
          else await approvalsApi.reject(detail.public_id, reason);
          message.success(approve ? '已通过' : '已驳回');
          setDetailOpen(false);
          setRefreshKey((k) => k + 1);
        } catch (e) {
          // antd v6：onOk 重抛 rejection 会产生 unhandled rejection，失败提示后不重抛
          message.error(e instanceof BizError ? e.message : '操作失败');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const columns: TableProps<ApprovalItem>['columns'] = [
    { title: '审核号', dataIndex: 'approval_no', width: 190 },
    {
      title: '业务',
      dataIndex: 'biz_type',
      width: 100,
      render: (v: string) => <Tag>{BIZ_LABEL[v] ?? v}</Tag>,
    },
    { title: '申请人', dataIndex: 'applicant_username', width: 120 },
    { title: '状态', dataIndex: 'result', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '申请时间', dataIndex: 'applied_at', width: 170, render: (v: string) => formatDateTime(v) },
    { title: '理由/意见', dataIndex: 'reason', ellipsis: true, render: (v: string) => v || '—' },
    {
      title: '操作',
      key: 'op',
      width: 90,
      render: (_, r) => (
        <Button size="small" onClick={() => void openDetail(r)}>
          {r.result === 'PENDING' ? '审核' : '查看'}
        </Button>
      ),
    },
  ];

  let detailParsed: Record<string, unknown> = {};
  if (detail?.apply_detail) {
    try {
      detailParsed = JSON.parse(detail.apply_detail) as Record<string, unknown>;
    } catch {
      detailParsed = {};
    }
  }

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          审核工作台
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          开户/解挂/解冻/销户/实名变更统一审核；驳回必填理由；重复审核被拒绝。
        </Typography.Paragraph>
      </div>
      <QueryTableShell<ApprovalItem>
        rowKey="public_id"
        columns={columns}
        query={query}
        filterKey={`${bizType ?? ''}|${result ?? ''}`}
        emptyText="无匹配审核记录"
        filters={
          <Space size={8} wrap>
            <Select
              style={{ width: 140 }}
              allowClear
              placeholder="全部业务"
              value={bizType}
              onChange={setBizType}
              options={Object.entries(BIZ_LABEL).map(([value, label]) => ({ value, label }))}
            />
            <Select
              style={{ width: 130 }}
              allowClear
              placeholder="全部状态"
              value={result}
              onChange={setResult}
              options={[
                { value: 'PENDING', label: '待审核' },
                { value: 'APPROVED', label: '已通过' },
                { value: 'REJECTED', label: '已驳回' },
              ]}
            />
          </Space>
        }
      />

      <Modal
        title={`审核详情 ${detail?.approval_no ?? ''}`}
        open={detailOpen}
        onCancel={() => setDetailOpen(false)}
        width={640}
        footer={
          detail?.result === 'PENDING' ? (
            <Space>
              <Button onClick={() => setDetailOpen(false)}>取消</Button>
              <Button danger loading={acting} onClick={() => act(false)}>
                驳回
              </Button>
              <Button type="primary" loading={acting} onClick={() => act(true)}>
                通过
              </Button>
            </Space>
          ) : (
            <Button onClick={() => setDetailOpen(false)}>关闭</Button>
          )
        }
        destroyOnHidden
      >
        {detail && (
          <Space orientation="vertical" size={12} style={{ width: '100%' }}>
            <Descriptions
              bordered
              size="small"
              column={1}
              styles={{ label: { width: 120 } }}
              items={[
                { key: 'biz', label: '业务类型', children: BIZ_LABEL[detail.biz_type] ?? detail.biz_type },
                { key: 'applicant', label: '申请人', children: detail.applicant_username },
                { key: 'status', label: '状态', children: <StatusTag status={detail.result} /> },
                { key: 'applied', label: '申请时间', children: formatDateTime(detail.applied_at) },
                ...(detail.business
                  ? [
                      {
                        key: 'bizobj',
                        label: '业务对象',
                        children: detail.business.account_no
                          ? `${detail.business.account_no}（${detail.business.currency_code ?? ''} / ${detail.business.account_status ?? ''}）`
                          : `${detail.business.application_no ?? ''}（${detail.business.currency_code ?? ''} / ${detail.business.application_status ?? ''}）`,
                      },
                    ]
                  : []),
                ...Object.entries(detailParsed)
                  .filter(([k]) => !k.includes('cipher') && !k.includes('bidx'))
                  .map(([k, v]) => ({ key: k, label: k, children: String(v) })),
              ]}
            />
            {detail.result === 'PENDING' && detail.biz_type === 'CREDIT_CARD' && (
              <Input
                addonBefore="审批额度（元）"
                placeholder="5000–50000，须在卡产品范围内"
                value={approvedLimit}
                onChange={(e) => setApprovedLimit(e.target.value.trim())}
              />
            )}
            {detail.result === 'PENDING' && (
              <Input.TextArea
                rows={2}
                placeholder="审核意见（通过可选）/ 驳回理由（必填）"
                value={reason}
                onChange={(e) => setReason(e.target.value)}
                maxLength={255}
              />
            )}
          </Space>
        )}
      </Modal>
    </Space>
  );
}