import React from 'react';
import ReactDOM from 'react-dom/client';
import { App as AntApp, ConfigProvider } from 'antd';
import zhCN from 'antd/locale/zh_CN';
import dayjs from 'dayjs';
import 'dayjs/locale/zh-cn';
import 'antd/dist/reset.css';
import { RouterProvider } from 'react-router-dom';
import { router } from '@/app/router';

dayjs.locale('zh-cn');

/**
 * 全局主题。colorPrimary 采用深蓝，对应组件验收表第 10 项
 * "采用清晰稳重的银行业务风格"。
 * 一次配置全局生效，各模块不再各自调色。
 * antd v6 仍然通过 theme.token 定制，reset.css 路径未变。
 */
const theme = {
  token: {
    colorPrimary: '#1a4b8c',
    colorInfo: '#1a4b8c',
    borderRadius: 6,
    fontSize: 14,
  },
};

ReactDOM.createRoot(document.getElementById('root') as HTMLElement).render(
  <React.StrictMode>
    <ConfigProvider locale={zhCN} theme={theme}>
      <AntApp>
        <RouterProvider router={router} />
      </AntApp>
    </ConfigProvider>
  </React.StrictMode>,
);
