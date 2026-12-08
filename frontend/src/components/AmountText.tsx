import { useEffect, useState } from 'react';
import { Typography } from 'antd';
import { formatAmount } from '@/utils/format';
import type { Decimal } from '@/types/api';

function prefersReducedMotion(): boolean {
  return (
    typeof window !== 'undefined' &&
    typeof window.matchMedia === 'function' &&
    window.matchMedia('(prefers-reduced-motion: reduce)').matches
  );
}

/**
 * 金额展示（B3 通用组件，AGENTS §4）。
 * value 必须是后端返回的十进制字符串；本组件只做字符串格式化，
 * 不做任何浮点运算。等宽数字对齐，便于列表纵向比较。
 *
 * - animate: 可选，仅作视觉渐进数字滚动，结束帧精确还原后端十进制格式化字符串。
 * - masked: 可选，ZA Bank 风格隐私隐藏模糊态。
 */
export default function AmountText({
  value,
  currency = 'CNY',
  scale = 2,
  strong = false,
  animate = false,
  masked = false,
}: {
  value: Decimal;
  currency?: string;
  scale?: number;
  strong?: boolean;
  animate?: boolean;
  masked?: boolean;
}) {
  const formatted = formatAmount(value, currency, scale);
  const [display, setDisplay] = useState(formatted);

  useEffect(() => {
    if (!animate || prefersReducedMotion() || typeof requestAnimationFrame !== 'function') {
      setDisplay(formatted);
      return;
    }
    // 仅拆解展示字符串中的整数部分做视觉过渡；结束帧严格回归 formatted 原串（AGENTS §4）
    const m = formatted.match(/^([^0-9-]*)([0-9,]+)(\.[0-9]+)?(.*)$/);
    if (!m) {
      setDisplay(formatted);
      return;
    }
    const prefix = m[1];
    const targetInt = Number.parseInt(m[2].replace(/,/g, ''), 10);
    const frac = m[3] ?? '';
    const suffix = m[4] ?? '';
    if (!Number.isFinite(targetInt) || targetInt === 0) {
      setDisplay(formatted);
      return;
    }
    const hasComma = m[2].includes(',');
    const start = performance.now();
    const dur = 520;
    let raf = 0;
    const step = (now: number) => {
      const t = Math.min(1, (now - start) / dur);
      if (t >= 1) {
        setDisplay(formatted);
        return;
      }
      const cur = Math.round(targetInt * (1 - Math.pow(1 - t, 3)));
      const intStr = hasComma ? cur.toLocaleString('en-US') : String(cur);
      setDisplay(`${prefix}${intStr}${frac}${suffix}`);
      raf = requestAnimationFrame(step);
    };
    raf = requestAnimationFrame(step);
    return () => cancelAnimationFrame(raf);
  }, [animate, formatted]);

  return (
    <Typography.Text
      strong={strong}
      className={`indbank-money indbank-sensitive${masked ? ' is-masked' : ''}`}
      style={{ fontVariantNumeric: 'tabular-nums' }}
      aria-label={masked ? '已隐藏金额' : undefined}
    >
      {animate ? display : formatted}
    </Typography.Text>
  );
}
