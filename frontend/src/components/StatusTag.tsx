import { Tag } from 'antd';

/**
 * 状态标签（B3 通用组件）。状态码 → 颜色 + 中文文案的统一映射，
 * 与需求 13.1 状态机 / 附录 C 状态编号同源；各页面不得自行配色。
 * 未知状态码原样展示（灰色），保证新增状态不白屏。
 */
const STATUS_MAP: Record<string, { color: string; label: string }> = {
  // 用户 / 账户 / 卡
  ACTIVE: { color: 'success', label: '正常' },
  DISABLED: { color: 'error', label: '已停用' },
  LOCKED: { color: 'warning', label: '已锁定' },
  FROZEN: { color: 'processing', label: '已冻结' },
  LOST: { color: 'warning', label: '已挂失' },
  CLOSED: { color: 'default', label: '已销户' },
  CLOSING: { color: 'warning', label: '销户中' },
  // 申请 / 审核
  PENDING: { color: 'gold', label: '待审核' },
  APPROVED: { color: 'success', label: '已通过' },
  REJECTED: { color: 'error', label: '已驳回' },
  CANCELLED: { color: 'default', label: '已撤销' },
  // 交易 / 订单
  SUCCESS: { color: 'success', label: '成功' },
  FAILED: { color: 'error', label: '失败' },
  PROCESSING: { color: 'processing', label: '处理中' },
  REVERSED: { color: 'warning', label: '已冲正' },
  // 存款 / 投资
  MATURED: { color: 'cyan', label: '已到期' },
  REDEEMED: { color: 'default', label: '已赎回' },
  // 会话
  REVOKED: { color: 'default', label: '已撤销' },
};

export default function StatusTag({ status }: { status: string }) {
  const s = STATUS_MAP[status] ?? { color: 'default', label: status };
  return <Tag color={s.color}>{s.label}</Tag>;
}