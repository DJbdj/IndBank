import axios, { type AxiosError } from 'axios';
import type { ApiEnvelope } from '@/types/api';

/**
 * 业务错误。两种来源：
 *   1. HTTP 200 但 envelope.code !== 0（后端业务校验失败）
 *   2. HTTP 4xx/5xx 或网络层异常
 * 页面统一 catch 这个类型，把 message 显示给用户（组件验收表第 3、9 项）。
 *
 * ⚠️ 注意写法：tsconfig 开启了 erasableSyntaxOnly，
 *    禁止构造函数参数属性（constructor(public readonly code: number) 这种），
 *    必须显式声明字段 + 在构造函数体内赋值。后续所有自定义 Error 都照这个写法。
 */
export class BizError extends Error {
  readonly code: number;
  readonly httpStatus: number | undefined;

  constructor(code: number, message: string, httpStatus?: number) {
    super(message);
    this.name = 'BizError';
    this.code = code;
    this.httpStatus = httpStatus;
  }
}

const http = axios.create({
  baseURL: '/api',
  timeout: 15000,
  withCredentials: true, // 会话 Cookie（indbank_sid / indbank_admin_sid）
});

/**
 * 401 统一处理钩子：auth store 加载时注册（清登录态 + 按端别跳登录页）。
 * 用注册式而非直接 import store，避免 http ↔ store 循环依赖。
 */
let unauthorizedHandler: (() => void) | null = null;
export function setUnauthorizedHandler(fn: () => void): void {
  unauthorizedHandler = fn;
}

http.interceptors.response.use(
  (resp) => resp,
  (err: AxiosError<ApiEnvelope>) => {
    const status = err.response?.status;
    const url = err.config?.url ?? '';
    // 登录入口自身的 401（凭据错误/锁定）交给页面展示，不做全局跳转
    const isAuthEntry = url.includes('/auth/login');

    if (status === 401 && !isAuthEntry) {
      if (unauthorizedHandler) unauthorizedHandler();
      else window.location.assign('/login');
    }

    const message =
      err.response?.data?.message ??
      (err.code === 'ECONNABORTED'
        ? '请求超时，请确认 WSL 中的后端服务已启动（端口 8080）'
        : status === undefined
          ? '无法连接后端服务，请确认已执行 scripts/wsl/run-backend.sh'
          : `请求失败（HTTP ${status}）`);

    // 业务码优先（后端 failAuto 已把 40101/40301 等同步到 HTTP 状态码）
    const code = err.response?.data?.code ?? status ?? -1;
    return Promise.reject(new BizError(code, message, status));
  },
);

async function unwrap<T>(env: ApiEnvelope<T>): Promise<T> {
  if (env.code !== 0) throw new BizError(env.code, env.message);
  return env.data;
}

/**
 * 幂等键生成器。
 * 组件验收表第 4 项要求"资金接口使用幂等键"，
 * B6 转账/消费/兑换调用 post 时传 { idempotent: true } 即自动附带请求头。
 * ⚠️ 必须是纯 UUID（36 位）：idempotency_key.idem_key 为 CHAR(36)（DI-16），
 * 旧实现拼 Date.now() 前缀会超长被 MariaDB 拒绝（B3 修正）。
 */
export function idempotencyKey(): string {
  const c = globalThis.crypto;
  if (c && 'randomUUID' in c) return c.randomUUID();
  // 非安全上下文兜底（localhost 开发环境均有 randomUUID，此分支仅防御）
  return 'xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx'.replace(/[xy]/g, (ch) => {
    const r = (Math.random() * 16) | 0;
    const v = ch === 'x' ? r : (r & 0x3) | 0x8;
    return v.toString(16);
  });
}

export const api = {
  get: async <T>(url: string, params?: object): Promise<T> =>
    unwrap((await http.get<ApiEnvelope<T>>(url, { params })).data),

  post: async <T>(
    url: string,
    body?: unknown,
    opts?: { idempotent?: boolean; timeout?: number },
  ): Promise<T> =>
    unwrap(
      (
        await http.post<ApiEnvelope<T>>(url, body, {
          timeout: opts?.timeout,
          headers: opts?.idempotent ? { 'Idempotency-Key': idempotencyKey() } : undefined,
        })
      ).data,
    ),

  put: async <T>(url: string, body?: unknown): Promise<T> =>
    unwrap((await http.put<ApiEnvelope<T>>(url, body)).data),

  patch: async <T>(url: string, body?: unknown): Promise<T> =>
    unwrap((await http.patch<ApiEnvelope<T>>(url, body)).data),

  del: async <T>(url: string): Promise<T> =>
    unwrap((await http.delete<ApiEnvelope<T>>(url)).data),
};

export { http };
