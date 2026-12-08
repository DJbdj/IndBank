import { App } from 'antd';
import type { ReactNode } from 'react';

/**
 * 危险操作二次确认（B3 通用组件，AGENTS §7 / 组件验收表第 5 项）。
 * 转账、兑换、赎回、买卖、挂失、销户等必须先展示关键内容再确认。
 *
 * antd v6：经 App.useApp() 取 modal 实例（消费全局主题），不用静态 Modal.confirm。
 * 用法（组件内）：
 *   const confirm = useConfirmAction();
 *   confirm({
 *     title: '确认转账',
 *     content: <Descriptions items={[...金额/收款人/账户...]} />,
 *     okText: '确认转账',
 *     onOk: () => transactionsApi.transfer(...),
 *   });
 * onOk 返回 Promise 时确认按钮自动 loading。
 * ⚠️ antd v6：onOk 内重抛 rejection 会产生 unhandled rejection（ActionButton 不接），
 *    失败提示请在 onOk 内 catch 后 message.error（与 B5/B6 各页一致）。
 */
export function useConfirmAction() {
  const { modal } = App.useApp();
  return (opts: {
    title: string;
    content: ReactNode;
    okText?: string;
    onOk: () => Promise<unknown> | void;
    danger?: boolean;
  }): void => {
    modal.confirm({
      title: opts.title,
      content: opts.content,
      okText: opts.okText ?? '确认执行',
      cancelText: '取消',
      okButtonProps: { danger: opts.danger ?? true },
      onOk: opts.onOk,
      mask: { closable: false },
    });
  };
}