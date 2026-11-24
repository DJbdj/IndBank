import { Typography } from 'antd';
import { formatAmount } from '@/utils/format';
import type { Decimal } from '@/types/api';

/**
 * 金额展示（B3 通用组件，AGENTS §4）。
 * value 必须是后端返回的十进制字符串；本组件只做字符串格式化，
 * 不做任何浮点运算。等宽数字对齐，便于列表纵向比较。
 */
export default function AmountText({
  value,
  currency = 'CNY',
  scale = 2,
  strong = false,
}: {
  value: Decimal;
  currency?: string;
  scale?: number;
  strong?: boolean;
}) {
  return (
    <Typography.Text strong={strong} style={{ fontVariantNumeric: 'tabular-nums' }}>
      {formatAmount(value, currency, scale)}
    </Typography.Text>
  );
}