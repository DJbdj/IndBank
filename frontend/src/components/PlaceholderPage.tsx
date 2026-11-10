import { Card, Empty, Typography } from 'antd';

interface Props {
  title: string;
  batch?: string;
}

/**
 * 未实现模块的占位页。
 * 保证菜单每一项都可点击、有明确反馈（组件验收表第 3 项），
 * 而不是白屏或 404。模块实现完成后删除对应引用即可。
 */
export default function PlaceholderPage({ title, batch }: Props) {
  return (
    <Card>
      <Typography.Title level={4} style={{ marginTop: 0 }}>
        {title}
      </Typography.Title>
      <Empty
        description={
          <span>
            该模块尚未实现
            {batch ? (
              <Typography.Text type="secondary">（计划批次：{batch}）</Typography.Text>
            ) : null}
          </span>
        }
      />
    </Card>
  );
}
