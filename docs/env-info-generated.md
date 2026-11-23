# IndBank 环境版本记录（自动生成）

> 由 `scripts/win/env-info.ps1` 于 2026-11-11 23:38:33 生成，请勿手工修改。
> 正式表述见 docs/环境说明.md

## 一、Windows 宿主机（前端开发与编译）

| 组件 | 实际版本 |
|---|---|
| 操作系统 | Microsoft Windows 11 家庭中文版 10.0.22631 |
| Git | git version 2.53.0.windows.3 |
| Bun | 1.4.4 |
| Node.js | 未安装 / 不可用 |
| npm | 未安装 / 不可用 |
| PowerShell | 5.1.22621.4391 |

## 二、WSL 配置

| 项目 | 值 |
|---|---|
| WSL 引擎版本 | WSL 版本: 2.6.2.0 |
| 网络模式 | mirrored |
| 默认发行版 | archlinux |

## 三、前端依赖（frontend/package.json）

```json
{
  "name": "indbank-frontend",
  "private": true,
  "version": "0.0.0",
  "type": "module",
  "scripts": {
    "dev": "vite",
    "build": "tsc -b && vite build",
    "preview": "vite preview",
    "typecheck": "tsc -b",
    "test": "vitest run",
    "test:watch": "vitest",
    "test:ui": "vitest --ui"
  },
  "dependencies": {
    "@ant-design/icons": "^6.3.4",
    "antd": "^6.7.0",
    "axios": "^1.21.1",
    "dayjs": "^1.11.23",
    "echarts": "^6.1.0",
    "echarts-for-react": "^3.0.6",
    "react": "^19.3.1",
    "react-dom": "^19.3.1",
    "react-router-dom": "^7.18.5",
    "zustand": "^5.1.0"
  },
  "devDependencies": {
    "@testing-library/jest-dom": "^7.0.1",
    "@testing-library/react": "^16.3.3",
    "@testing-library/user-event": "^14.6.9",
    "@types/node": "^26.6.6",
    "@types/react": "^19.3.0",
    "@types/react-dom": "^19.3.0",
    "@vitejs/plugin-react": "^6.1.2",
    "jsdom": "^31.0.0",
    "oxlint": "^1.90.0",
    "typescript": "~7.0.2",
    "vite": "^8.3.6",
    "vitest": "^5.1.0"
  }
}
```

## 四、WSL Kali（后端运行 + 数据库；编译在云端构建节点，见 docs/BUILD_REPORT.md）

```
发行版          : Kali GNU/Linux Rolling
内核            : 6.6.87.2-microsoft-standard-WSL2
网络模式        : mirrored
g++             : g++ (Debian 15.2.0-17) 15.2.0
cmake           : 未安装
ccache          : 未安装
MariaDB server  : mariadbd  Ver 11.8.6-MariaDB-4 from Debian for debian-linux-gnu on x86_64 (-- Please help get to 10k stars at https://github.com/MariaDB/Server)
MariaDB client  : mariadb from 11.8.6-MariaDB, client 15.2 for debian-linux-gnu (x86_64) using  EditLine wrapper
Drogon (apt)    : 非 apt 安装或未安装
drogon_ctl      : 未安装
libmariadb-dev  : 未安装
libjsoncpp-dev  : 未安装
编译目录        : /home/djbdj/build/indbank-backend

--- /mnt/e 挂载选项（应含 metadata）---
E:\ on /mnt/e type 9p (rw,noatime,aname=drvfs;path=E:\;uid=1000;gid=1000;symlinkroot=/mnt/,cache=5,access=client,msize=65536,trans=fd,rfd=6,wfd=6)

--- MariaDB 关键变量 ---
sudo: a password is required
(MariaDB 未启动或无免密 sudo 权限——可先在 Kali 终端里 sudo -v 缓存凭据后重跑)

--- systemd 状态 ---
systemd
```

## 五、端口占用快照（mirrored 模式下 Windows 与 WSL 共享端口空间）

```
(8080/5173/4173/3306 当前均无监听进程)
```
