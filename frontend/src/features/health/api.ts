import { api } from '@/services/http';
import type { DbProbe } from '@/types/api';

/**
 * 每个 feature 的接口调用集中在本文件，页面组件不直接 import axios。
 * B3 起所有模块都照这个约定：features/<模块>/api.ts
 */
export const healthApi = {
  ping: () => api.get<{ pong: boolean; service: string }>('/health/ping'),
  dbProbe: () => api.get<DbProbe>('/health/db'),
};
