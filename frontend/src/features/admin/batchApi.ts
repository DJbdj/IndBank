import { api } from '@/services/http';
import type {
  BatchJobItem,
  BatchJobLogItem,
  BatchRunResult,
  PageQuery,
  PageResult,
} from '@/types/api';

/**
 * 业务日批处理（接口清单 §3.13，CP2 杠杆组件）。
 * 管理员指定业务日期触发；UK(job_type,biz_date) 防重复执行；
 * FAILED/PARTIAL 可重试 ≤3 次，SP 按对象幂等跳过已处理项。
 */
export const batchApi = {
  list: (params: PageQuery & { job_type?: string; status?: string }) =>
    api.get<PageResult<BatchJobItem>>('/v1/admin/batch-jobs', params),

  run: (jobType: string, bizDate: string) =>
    api.post<BatchRunResult>(`/v1/admin/batch-jobs/${jobType}/run`, { biz_date: bizDate }),

  logs: (publicId: string, params: PageQuery & { result?: string }) =>
    api.get<PageResult<BatchJobLogItem>>(`/v1/admin/batch-jobs/${publicId}/logs`, params),
};

/** 任务类型中文映射（与后端 jobSpecs 注册表同源） */
export const JOB_TYPE_LABEL: Record<string, string> = {
  DEPOSIT_MATURITY: '定期存款到期结息',
  DEMAND_INTEREST: '活期季度结息',
  WEALTH_MATURITY: '理财到期兑付',
  CREDIT_BILL: '信用卡账单出账',
  IDEM_CLEANUP: '幂等记录清理',
  LIMIT_RESET: '限额日重置（惰性）',
  FX_COLLECT: '外汇行情采集',
  CRYPTO_COLLECT: '加密行情采集',
};