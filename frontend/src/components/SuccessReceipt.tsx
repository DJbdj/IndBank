import { Card, Space, Typography } from 'antd';
import type { ReactNode } from 'react';

/**
 * Wise / ZA Bank 风格电子回单成功卡片：
 * 带弹性弹出底圆 + SVG stroke-dashoffset 勾线描边动画。
 */
export default function SuccessReceipt({
  title,
  subtitle,
  children,
}: {
  title: string;
  subtitle?: string;
  children: ReactNode;
}) {
  return (
    <Card size="small" className="indbank-receipt">
      <Space align="start" size={14} style={{ width: '100%' }}>
        <div className="indbank-check-wrap" aria-hidden="true">
          <svg className="indbank-check-svg" viewBox="0 0 24 24">
            <path d="M5 12.5l4.5 4.5L19 7.5" />
          </svg>
        </div>
        <Space orientation="vertical" size={4} style={{ flex: 1 }}>
          <Typography.Text strong style={{ fontSize: 15, color: 'var(--ib-forest)' }}>
            {title}
          </Typography.Text>
          {subtitle ? (
            <Typography.Text type="secondary" style={{ fontSize: 12 }}>
              {subtitle}
            </Typography.Text>
          ) : null}
          {children}
        </Space>
      </Space>
    </Card>
  );
}
