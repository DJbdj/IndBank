import { useCallback, useState } from 'react';
import {
  Alert,
  Button,
  Card,
  Descriptions,
  Empty,
  Space,
  Steps,
  Tag,
  Typography,
} from 'antd';
import { CheckCircleOutlined, ReloadOutlined } from '@ant-design/icons';
import { BizError } from '@/services/http';
import { healthApi } from '@/features/health/api';
import type { DbProbe } from '@/types/api';

/**
 * B0 环境自检页（CP10 起仅管理端 /admin/health 可见，探针接口挂
 * AuthFilter+AdminFilter；用户端菜单与路由已移除）。
 * 一次点击验证全链路：浏览器 → Vite 代理 → Drogon → MariaDB。
 * 同时把组件验收表第 3 项要求的四种交互状态（加载中 / 成功 / 失败 / 空数据）全部演示一遍。
 *
 * ⚠️ 本文件按 antd v6 API 编写，后续所有模块统一沿用，不要再引入 v5 弃用写法：
 *    Space       用 orientation（不是 direction）
 *    Alert       用 title（不是 message）
 *    Steps items 用 content（不是 description）
 *    Descriptions 用 items + styles.label（不是 children + labelStyle）
 *    这些在 v6 只是控制台警告、功能仍可用，但 v7 会移除。
 */
export default function HealthPage() {
  const [loading, setLoading] = useState(false);
  const [data, setData] = useState<DbProbe | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [checkedAt, setCheckedAt] = useState<string | null>(null);

  const runProbe = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const res = await healthApi.dbProbe();
      setData(res);
      setCheckedAt(new Date().toLocaleString('zh-CN'));
    } catch (e) {
      setData(null);
      setCheckedAt(null);
      setError(e instanceof BizError ? e.message : '未知错误，请查看浏览器控制台');
    } finally {
      setLoading(false);
    }
  }, []);

  const reachedDb = data !== null && data.ok === 1;

  // antd v6：Descriptions 用 items 数组，不再用 <Descriptions.Item> children
  const descItems = data
    ? [
        {
          key: 'status',
          label: '链路状态',
          children: (
            <Tag icon={<CheckCircleOutlined />} color={reachedDb ? 'success' : 'error'}>
              {reachedDb ? '全部打通' : '返回异常'}
            </Tag>
          ),
        },
        { key: 'ok', label: 'SELECT 1 结果', children: String(data.ok) },
        { key: 'ver', label: 'MariaDB 版本', children: data.ver || '—' },
        { key: 'db', label: '当前数据库', children: data.db || '—' },
        { key: 'ts', label: '数据库服务器时间', children: data.ts || '—' },
        { key: 'at', label: '本次检测时间（浏览器）', children: checkedAt ?? '—' },
      ]
    : [];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          环境自检
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          验证开发环境三段链路是否全部打通。本页不涉及任何业务数据。
        </Typography.Paragraph>
      </div>

      <Card size="small">
        <Steps
          size="small"
          current={reachedDb ? 3 : error ? 1 : 0}
          status={error ? 'error' : reachedDb ? 'finish' : 'process'}
          items={[
            { title: '浏览器 → Vite', content: '页面已渲染' },
            { title: 'Vite 代理 → Drogon', content: '/api 转发到 WSL:8080' },
            { title: 'Drogon → MariaDB', content: '执行 SELECT 1' },
            { title: '链路打通', content: '返回数据库版本与时间' },
          ]}
        />
      </Card>

      <Card
        title="链路探测：SELECT 1"
        extra={
          <Button type="primary" icon={<ReloadOutlined />} loading={loading} onClick={runProbe}>
            执行探测
          </Button>
        }
      >
        {/* 状态一：加载中 */}
        {loading && <Alert type="info" showIcon title="正在查询数据库…" />}

        {/* 状态二：失败（后端未启动时会走到这里，这是预期的正常表现） */}
        {!loading && error && (
          <Alert
            type="error"
            showIcon
            title="探测失败"
            description={
              <Space orientation="vertical" size={4}>
                <span>{error}</span>
                <Typography.Text type="secondary" style={{ fontSize: 12 }}>
                  排查顺序：① WSL 中 <code>systemctl is-active mariadb</code> 是否为 active
                  　② WSL 中是否已执行 <code>bash scripts/wsl/dev-backend.sh</code>
                  　③ Windows 中 <code>curl.exe http://localhost:8080/api/health/ping</code> 是否返回
                  code:0
                </Typography.Text>
              </Space>
            }
          />
        )}

        {/* 状态三：空数据 */}
        {!loading && !error && !data && <Empty description="尚未执行探测" />}

        {/* 状态四：成功 */}
        {!loading && data && (
          <Descriptions
            bordered
            size="small"
            column={1}
            styles={{ label: { width: 200 } }}
            items={descItems}
          />
        )}
      </Card>
    </Space>
  );
}
