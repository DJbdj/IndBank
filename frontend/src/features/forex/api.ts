import { api } from '@/services/http';
import type {
  FxOrderItem,
  FxQuoteResult,
  FxOrderResult,
  FxRatesResult,
  PageQuery,
  PageResult,
} from '@/types/api';

/**
 * 外汇兑换接口（接口清单 §3.10，CP6/C4）。
 * 成交为资金写接口：idempotent: true。
 * 购汇用现汇卖出价 / 结汇用现汇买入价（BR-FX-01）；报价 60s 后端校验。
 */
export const fxApi = {
  rates: () => api.get<FxRatesResult>('/v1/fx/rates'),

  quote: (body: {
    direction: 'BUY_FOREX' | 'SELL_FOREX';
    from_currency: string;
    to_currency: string;
    from_amount: string;
  }) => api.post<FxQuoteResult>('/v1/fx/quotes', body),

  order: (body: { quote_id: string; trade_password: string }) =>
    api.post<FxOrderResult>('/v1/fx/orders', body, { idempotent: true }),

  orders: (params: PageQuery & { direction?: string }) =>
    api.get<PageResult<FxOrderItem>>('/v1/fx/orders', params),
};