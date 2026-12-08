import { useState } from 'react';
import { Space, Tabs } from 'antd';
import PageHeader from '@/components/PageHeader';
import WealthPage from '@/features/investments/pages/WealthPage';
import FundPage from '@/features/investments/pages/FundPage';

/** 理财与基金入口（CP3/C2）：两类产品共用 investment_* 表结构，页面分 Tab */
export default function InvestmentsPage() {
  const [tab, setTab] = useState('wealth');
  return (
    <Space orientation="vertical" size={20} style={{ width: '100%' }}>
      <PageHeader
        title="理财与基金"
        description="固定期限理财与净值型基金模拟申购/赎回；投资收益与风险等级按产品规则揭示。"
      />
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          { key: 'wealth', label: '理财', children: <WealthPage /> },
          { key: 'funds', label: '基金', children: <FundPage /> },
        ]}
      />
    </Space>
  );
}
