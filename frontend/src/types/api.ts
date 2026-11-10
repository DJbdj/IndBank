/**
 * 后端统一响应体。与 C++ 侧 bank::ok() / bank::fail() 严格对应。
 * code === 0 表示成功；非 0 为业务错误码（5 位，见 docs/接口清单.md）。
 */
export interface ApiEnvelope<T = unknown> {
  code: number;
  message: string;
  data: T;
}

/** 分页结果统一结构（组件验收表第 6 项：列表支持分页、筛选、排序） */
export interface PageResult<T> {
  list: T[];
  total: number;
  page: number;
  pageSize: number;
}

/** 分页查询入参 */
export interface PageQuery {
  page?: number;
  pageSize?: number;
}

/** B0 环境自检探针返回 */
export interface DbProbe {
  ok: number;
  ver: string;
  db: string;
  ts: string;
}

/**
 * ⚠️ 全局约定：金额、汇率、利率、加密资产数量一律用 string 传输。
 * 规划要求"金额、汇率和加密资产数量在接口中使用十进制字符串；
 * 前端不使用普通浮点计算结果作为最终成交依据"。
 * 现在写成 number，B6 资金引擎会全量返工。
 */
export type Decimal = string;
