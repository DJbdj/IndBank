import { api } from '@/services/http';
import type { AccountItem, PageQuery, PageResult } from '@/types/api';

/**
 * 账户接口（接口清单 §3.3）。B3 只实现只读列表（最小闭环演示），
 * 开户申请/挂失/解挂/销户/模拟存入在 B5/B6 扩展。
 * 金额字段全部为 Decimal 字符串，可用余额由后端 SQL 计算。
 */
export const accountsApi = {
  list: (params: PageQuery) => api.get<PageResult<AccountItem>>('/v1/accounts', params),
};