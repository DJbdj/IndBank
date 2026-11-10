# IndBank · 个人网上银行系统

数据库课程设计（任务3：网上银行）实现。前后端分离架构。

## 技术栈

| 层次 | 技术 | 运行位置 |
|---|---|---|
| 前端 | React + TypeScript + Vite + Ant Design | **Windows** |
| 路由 / 状态 | React Router / Zustand | Windows |
| 请求 / 图表 | Axios / ECharts | Windows |
| 测试 | Vitest + React Testing Library | Windows |
| 后端 | C++20 + Drogon + CMake | **WSL Kali** |
| 数据库 | MariaDB + InnoDB（utf8mb4） | **WSL Kali** |
| 包管理 | Bun（锁文件 `bun.lock`） | Windows |

## 运行拓扑

```text
Windows 浏览器
    ↓ http://localhost:5173
Windows: Vite dev server (React + TS)
    ↓ /api 代理
WSL Kali: Drogon API  :8080
    ↓ 127.0.0.1:3306
WSL Kali: MariaDB (online_banking)
