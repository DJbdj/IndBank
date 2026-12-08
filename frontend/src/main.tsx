import React from 'react';
import ReactDOM from 'react-dom/client';
import { App as AntApp, ConfigProvider } from 'antd';
import zhCN from 'antd/locale/zh_CN';
import dayjs from 'dayjs';
import 'dayjs/locale/zh-cn';
import 'antd/dist/reset.css';
import '@/styles/theme.css';
import { RouterProvider } from 'react-router-dom';
import { router } from '@/app/router';
import { userTheme } from '@/styles/antdTheme';

dayjs.locale('zh-cn');

/**
 * 全局主题（对齐 Wise 最新 Neptune/WDS 视觉体系）：
 * 亮青柠 (#9fe870) + 深森林绿 (#163300) + 纯白画布 (#ffffff) + 鼠尾草石中性面 (#ecefeb)。
 * 管理端在 AdminLayout 与管理端登录页内通过嵌套 ConfigProvider 切换为高密度运营变体。
 */
ReactDOM.createRoot(document.getElementById('root') as HTMLElement).render(
  <React.StrictMode>
    <ConfigProvider locale={zhCN} theme={userTheme}>
      <AntApp>
        <RouterProvider router={router} />
      </AntApp>
    </ConfigProvider>
  </React.StrictMode>,
);
