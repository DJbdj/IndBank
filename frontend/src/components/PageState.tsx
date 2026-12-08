import { Alert, Button, Empty, Spin } from 'antd';
import { ReloadOutlined } from '@ant-design/icons';
import type { ReactNode } from 'react';

/**
 * 非表格查询的四态包装（B3 通用组件，组件验收表第 3 项）。
 * 加载中 / 失败（可重试）/ 空数据 / 成功，参考 HealthPage 的状态划分。
 */
export default function PageState({
  loading,
  error,
  empty = false,
  emptyText = '暂无数据',
  onRetry,
  children,
}: {
  loading: boolean;
  error?: string | null;
  empty?: boolean;
  emptyText?: string;
  onRetry?: () => void;
  children: ReactNode;
}) {
  if (loading) {
    return (
      <div className="indbank-state-enter" style={{ textAlign: 'center', padding: 48 }}>
        <Spin description="加载中…" size="large">
          <div style={{ minHeight: 60 }} />
        </Spin>
      </div>
    );
  }
  if (error) {
    return (
      <div className="indbank-state-enter">
        <Alert
          type="error"
          showIcon
          title="加载失败"
          description={error}
          action={
            onRetry ? (
              <Button size="small" icon={<ReloadOutlined />} onClick={onRetry}>
                重试
              </Button>
            ) : undefined
          }
        />
      </div>
    );
  }
  if (empty) {
    return (
      <div className="indbank-state-enter" style={{ padding: '24px 0' }}>
        <Empty description={emptyText} />
      </div>
    );
  }
  return <div className="indbank-state-enter">{children}</div>;
}