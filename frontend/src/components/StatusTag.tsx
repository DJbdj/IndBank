/**
 * 状态标签（B3 通用组件）。状态码 → 语义色阶 + 中文文案的统一映射，
 * 采用低饱和底色 + 6px 实心状态灯（金融工具风格），替代高饱和塑料胶囊。
 * 未知状态码原样展示（中性灰），保证新增状态不白屏。
 */
type StatusTone = 'success' | 'warning' | 'error' | 'info' | 'neutral';

const STATUS_MAP: Record<string, { tone: StatusTone; label: string }> = {
  // 用户 / 账户 / 卡
  ACTIVE: { tone: 'success', label: '正常' },
  DISABLED: { tone: 'error', label: '已停用' },
  LOCKED: { tone: 'warning', label: '已锁定' },
  FROZEN: { tone: 'info', label: '已冻结' },
  LOST: { tone: 'warning', label: '已挂失' },
  CLOSED: { tone: 'neutral', label: '已销户' },
  CLOSING: { tone: 'warning', label: '销户中' },
  // 申请 / 审核
  PENDING: { tone: 'warning', label: '待审核' },
  APPROVED: { tone: 'success', label: '已通过' },
  REJECTED: { tone: 'error', label: '已驳回' },
  CANCELLED: { tone: 'neutral', label: '已撤销' },
  // 交易 / 订单
  SUCCESS: { tone: 'success', label: '成功' },
  FAILED: { tone: 'error', label: '失败' },
  PROCESSING: { tone: 'info', label: '处理中' },
  REVERSED: { tone: 'warning', label: '已冲正' },
  // 存款 / 投资
  MATURED: { tone: 'info', label: '已到期' },
  REDEEMED: { tone: 'neutral', label: '已赎回' },
  // 信用卡账单
  UNPAID: { tone: 'warning', label: '未还款' },
  PARTIALLY_PAID: { tone: 'info', label: '部分还款' },
  PAID: { tone: 'success', label: '已还清' },
  OVERDUE: { tone: 'error', label: '已逾期' },
  // 会话
  REVOKED: { tone: 'neutral', label: '已撤销' },
};

export default function StatusTag({ status }: { status: string }) {
  const s = STATUS_MAP[status] ?? { tone: 'neutral', label: status };
  return (
    <span className={`indbank-status-pill indbank-status-${s.tone}`}>
      <span className="indbank-status-dot" aria-hidden="true" />
      <span>{s.label}</span>
    </span>
  );
}
