import { defineConfig } from 'vitest/config'
import react from '@vitejs/plugin-react'
import { fileURLToPath } from 'node:url'

/**
 * 后端地址。
 *
 * 默认 http://127.0.0.1:8080 —— WSL 已配置 mirrored 网络模式，
 * Windows 与 WSL 共享 localhost，无需查询 WSL IP，也不受重启后地址变化影响。
 *
 * 兜底（万一 loopback 不通）：
 *   PS> $env:OB_API_TARGET = "http://$((wsl -d kali hostname -I).Trim()):8080"
 *   PS> bun run dev
 */
const apiTarget = process.env.OB_API_TARGET ?? 'http://127.0.0.1:8080'

const apiProxy = {
  '/api': {
    target: apiTarget,
    changeOrigin: true,
    xfwd: true,
    headers: {
      Origin: 'http://127.0.0.1:5173',
    },
  },
}

export default defineConfig({
  plugins: [react()],

  resolve: {
    // 用 import.meta.url 而非 __dirname：
    // package.json 带 "type": "module"，vite.config.ts 以 ESM 加载时 __dirname 不存在。
    // 这里必须与 tsconfig.app.json 的 paths 保持一致，否则
    // "编辑器不报错但运行时 404" 或反之。
    alias: {
      '@': fileURLToPath(new URL('./src', import.meta.url)),
    },
  },

  server: {
    host: true,
    port: 5173,
    strictPort: true, // 端口被占时直接报错退出，而不是静默换端口
    proxy: apiProxy,
  },

  // preview 也必须配代理。
  // 否则 `bun run build && bun run preview` 会全是网络错误，
  // 无法验证"构建产物脱离 dev server 仍可运行"这条兼容性要求。
  preview: {
    host: '127.0.0.1',
    port: 4173,
    strictPort: true,
    proxy: apiProxy,
  },

  build: {
    outDir: 'dist',
    sourcemap: true,
    emptyOutDir: true,
    chunkSizeWarningLimit: 1500,
  },

  test: {
    environment: 'jsdom',
    globals: true,
    setupFiles: './src/test/setup.ts', // Phase 5 才创建，现在跑 test 会报文件不存在，属正常
    css: false,
  },
})

// 启动时打印代理目标，排查跨系统连通性问题时一眼看到
console.log(`\n[indbank] /api  →  ${apiTarget}\n`)
