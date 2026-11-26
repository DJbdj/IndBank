/** 交易类型中文映射（D7 矩阵，与后端 kTxnTypes 同源） */
export const TXN_LABEL: Record<string, string> = {
  TRANSFER: '转账',
  PAYMENT: '消费',
  DEPOSIT_IN: '定期存入',
  DEPOSIT_OUT: '定期支取',
  WM_BUY: '理财购买',
  WM_REDEEM: '理财赎回',
  FUND_SUB: '基金申购',
  FUND_REDEEM: '基金赎回',
  FX_EXCHANGE: '外汇兑换',
  CRYPTO_BUY: '加密买入',
  CRYPTO_SELL: '加密卖出',
  CARD_PAY: '信用卡消费',
  CARD_REPAY: '信用卡还款',
  DEMO_DEPOSIT: '演示入金',
  INTEREST: '结息',
  REVERSAL: '冲正',
};