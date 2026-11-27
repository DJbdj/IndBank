import { api } from '@/services/http';
import type {
  AdminStats,
  CreditCardStats,
  InvestmentStats,
  TransactionStats,
} from '@/types/api';

/**
 * 基础统计接口（接口清单 §3.12，CP5/B8a）。
 * 只返回聚合结果；金额 Decimal 字符串；图表展示前端不做浮点成交运算，
 * echarts 数值轴仅用于可视化（AGENTS §4：展示格式化用 utils）。
 */
export const statsApi = {
  transactions: (params?: { start_date?: string; end_date?: string }) =>
    api.get<TransactionStats>('/v1/stats/transactions', params),

  investment: () => api.get<InvestmentStats>('/v1/stats/investment'),

  creditCard: () => api.get<CreditCardStats>('/v1/stats/credit-card'),

  admin: () => api.get<AdminStats>('/v1/admin/stats'),
};