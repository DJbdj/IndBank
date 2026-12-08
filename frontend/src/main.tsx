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
 * 全局主题：青柠绿 (#b6f24a) + 深森林墨 (#0f2a1d) + 暖白纸底 (#f5f6f0)。
 * 管理端在 AdminLayout 与管理端登录页内通过嵌套 ConfigProvider 切换为沉稳变体。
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
