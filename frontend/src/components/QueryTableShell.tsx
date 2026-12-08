import { useEffect, useState } from 'react';
import type { ReactNode } from 'react';
import { Alert, Button, Empty, Space, Table } from 'antd';
import { ReloadOutlined } from '@ant-design/icons';
import type { TableProps } from 'antd';
import { BizError } from '@/services/http';
import type { PageResult } from '@/types/api';

/**
 * 查询表格壳（B3 通用组件，组件验收表第 3、6 项）。
 * 统一承载：加载中 / 成功 / 空数据 / 失败 四态 + 分页 + 筛选条件保留。
 *
 * 用法：父组件持有筛选条件状态（filterKey 为其序列化值），
 * 筛选变化 → 自动回到第 1 页重查；翻页/改页大小不丢筛选。
 * query 只接收 { page, size }，筛选参数由父组件闭包进 query 回调
 * （建议 useCallback 包裹，依赖筛选条件）。
 * 内置请求竞态防护：过期响应不覆盖新状态。
 */
export default function QueryTableShell<T extends object>({
  rowKey,
  columns,
  query,
  filterKey = '',
  filters,
  toolbar,
  emptyText = '暂无数据',
  onData,
  surface = false,
}: {
  rowKey: keyof T | ((record: T, index?: number) => string);
  columns: TableProps<T>['columns'];
  query: (params: { page: number; size: number }) => Promise<PageResult<T>>;
  filterKey?: string;
  filters?: ReactNode;
  toolbar?: ReactNode;
  emptyText?: string;
  onData?: (res: PageResult<T>) => void;
  surface?: boolean;
}) {
  const [page, setPage] = useState(1);
  const [size, setSize] = useState(20);
  const [data, setData] = useState<PageResult<T> | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [reloadKey, setReloadKey] = useState(0);

  // 筛选条件变化 → 回第 1 页（条件本身由父组件保留）
  useEffect(() => {
    setPage(1);
  }, [filterKey]);

  useEffect(() => {
    let cancelled = false;
    setLoading(true);
    setError(null);
    query({ page, size })
      .then((res) => {
        if (!cancelled) {
          setData(res);
          onData?.(res);
        }
      })
      .catch((e: unknown) => {
        if (cancelled) return;
        setData(null);
        setError(e instanceof BizError ? e.message : '查询失败，请稍后重试');
      })
      .finally(() => {
        if (!cancelled) setLoading(false);
      });
    return () => {
      cancelled = true;
    };
  }, [query, page, size, reloadKey]);

  const content = (
    <Space orientation="vertical" size={12} style={{ width: '100%' }}>
      {(filters || toolbar) && (
        <div style={{ display: 'flex', gap: 12, flexWrap: 'wrap', alignItems: 'center' }}>
          {filters}
          <span style={{ marginLeft: 'auto' }}>{toolbar}</span>
        </div>
      )}

      {error && !loading && (
        <Alert
          type="error"
          showIcon
          title="查询失败"
          description={error}
          action={
            <Button size="small" icon={<ReloadOutlined />} onClick={() => setReloadKey((k) => k + 1)}>
              重试
            </Button>
          }
        />
      )}

      <Table<T>
        rowKey={rowKey}
        columns={columns}
        dataSource={data?.list ?? []}
        loading={loading}
        size="medium"
        scroll={{ x: 'max-content' }}
        locale={{ emptyText: <Empty description={emptyText} /> }}
        pagination={{
          current: page,
          pageSize: size,
          total: data?.total ?? 0,
          showSizeChanger: true,
          showTotal: (t) => `共 ${t} 条`,
          onChange: (p, s) => {
            setPage(p);
            setSize(s);
          },
        }}
      />
    </Space>
  );

  return surface ? <div className="indbank-surface-panel-tight">{content}</div> : content;
}