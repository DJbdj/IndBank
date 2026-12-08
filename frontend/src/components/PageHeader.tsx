import { Space, Typography } from 'antd';
import type { ReactNode } from 'react';

/**
 * 统一页面抬头组件（去模板化）：
 * 左对齐标题（含可选行内附属控件如隐私切换）+ 限宽精炼副说明 + 右侧唯一主操作槽位，
 * 底部以 1px 细线与正文分隔，全站保持统一呼吸感与对齐基线。
 */
export default function PageHeader({
  title,
  titleExtra,
  description,
  actions,
}: {
  title: ReactNode;
  titleExtra?: ReactNode;
  description?: ReactNode;
  actions?: ReactNode;
}) {
  return (
    <header className="indbank-page-head">
      <div>
        <Space size={10} align="center">
          <Typography.Title level={3} className="indbank-page-head-title">
            {title}
          </Typography.Title>
          {titleExtra}
        </Space>
        {description ? (
          <Typography.Paragraph className="indbank-page-head-desc">{description}</Typography.Paragraph>
        ) : null}
      </div>
      {actions ? <Space size={8} wrap>{actions}</Space> : null}
    </header>
  );
}
