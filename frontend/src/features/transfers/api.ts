import { api } from '@/services/http';
import type {
  PageQuery,
  PageResult,
  RecipientInfo,
  TransactionDetail,
  TransactionItem,
  TransferResult,
} from '@/types/api';

/**
 * 资金引擎 Part1 接口（接口清单 §3.5 / §4.1，B6）。
 * 转账为资金写接口：必须 idempotent: true（AGENTS §6，http.ts 自动附 UUID 键）。
 * 金额一律 Decimal 字符串；运算在后端 SQL DECIMAL 内完成。
 */
export const transfersApi = {
  validateRecipient: (toAccountNo: string) =>
    api.post<RecipientInfo>('/v1/transfers/validate-recipient', { to_account_no: toAccountNo }),

  transfer: (body: {
    from_account_id: string;
    to_account_no: string;
    amount: string;
    trade_password: string;
    remark?: string;
  }) => api.post<TransferResult>('/v1/transfers', body, { idempotent: true }),

  list: (params: PageQuery & { txn_type?: string; status?: string; start_date?: string; end_date?: string }) =>
    api.get<PageResult<TransactionItem>>('/v1/transactions', params),

  detail: (publicId: string) => api.get<TransactionDetail>(`/v1/transactions/${publicId}`),
};