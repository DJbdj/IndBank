import { useState } from 'react';
import { Tabs } from 'antd';
import WealthPage from '@/features/investments/pages/WealthPage';
import FundPage from '@/features/investments/pages/FundPage';

/** 理财与基金入口（CP3/C2）：两类产品共用 investment_* 表结构，页面分 Tab */
export default function InvestmentsPage() {
  const [tab, setTab] = useState('wealth');
  return (
    <Tabs
      activeKey={tab}
      onChange={setTab}
      items={[
        { key: 'wealth', label: '理财', children: <WealthPage /> },
        { key: 'funds', label: '基金', children: <FundPage /> },
      ]}
    />
  );
}