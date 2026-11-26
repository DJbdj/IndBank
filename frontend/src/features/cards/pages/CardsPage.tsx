import { useCallback, useEffect, useState } from 'react';
import { App, Button, Space, Table, Tag, Typography } from 'antd';
import type { TableProps } from 'antd';
import PageState from '@/components/PageState';
import StatusTag from '@/components/StatusTag';
import { useConfirmAction } from '@/components/ConfirmAction';
import { cardsApi } from '@/features/accounts/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { CardItem } from '@/types/api';

/**
 * 我的借记卡（FR-ACCT-06/07）：挂失即时生效（二次确认）；解挂走审核申请。
 * 挂失后禁止转出/消费/购买，允许转入/还款（BR-ACC-03）。
 */
export default function CardsPage() {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [list, setList] = useState<CardItem[] | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const res = await cardsApi.list();
      setList(res.list);
    } catch (e) {
      setList(null);
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const doLoss = (c: CardItem) => {
    confirm({
      title: '确认挂失该卡？',
      content: (
        <Space orientation="vertical" size={4}>
          <span>卡号：{c.card_no}</span>
          <span>关联账户：{c.account_no}（{c.currency_code}）</span>
          <Typography.Text type="danger">
            挂失即时生效：账户与卡同时置为挂失，禁止转出/消费/购买；允许转入/还款。解挂需管理员审核。
          </Typography.Text>
        </Space>
      ),
      okText: '确认挂失',
      onOk: async () => {
        await cardsApi.loss(c.public_id);
        message.success('挂失已生效');
        await load();
      },
    });
  };

  const doUnloss = (c: CardItem) => {
    confirm({
      title: '提交解挂申请？',
      content: `卡号 ${c.card_no} 的解挂申请将提交管理员审核，审核通过后账户与卡恢复正常。`,
      okText: '提交申请',
      danger: false,
      onOk: async () => {
        await cardsApi.unloss(c.public_id, '卡片找回，申请解挂');
        message.success('解挂申请已提交');
        await load();
      },
    });
  };

  const columns: TableProps<CardItem>['columns'] = [
    { title: '卡号（脱敏）', dataIndex: 'card_no', width: 240, render: (v: string) => <Typography.Text code>{v}</Typography.Text> },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '关联账户', dataIndex: 'account_no', width: 200 },
    { title: '币种', dataIndex: 'currency_code', width: 70, render: (v: string) => <Tag>{v}</Tag> },
    { title: '账户状态', dataIndex: 'account_status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '发卡时间', dataIndex: 'issued_at', width: 170, render: (v: string) => formatDateTime(v) },
    {
      title: '操作',
      key: 'op',
      width: 140,
      render: (_, c) => (
        <Space size={4}>
          {c.status === 'ACTIVE' && (
            <Button size="small" danger onClick={() => doLoss(c)}>
              挂失
            </Button>
          )}
          {c.status === 'LOST' && (
            <Button size="small" onClick={() => doUnloss(c)}>
              解挂申请
            </Button>
          )}
        </Space>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          我的借记卡
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          卡号脱敏展示；完整卡号查看需交易密码（B6 开放）。挂失即时生效，解挂走审核。
        </Typography.Paragraph>
      </div>
      <PageState loading={loading} error={error} empty={list !== null && list.length === 0} emptyText="暂无借记卡（开户审核通过后自动发卡）" onRetry={() => void load()}>
        <Table<CardItem> rowKey="public_id" columns={columns} dataSource={list ?? []} size="medium" pagination={false} scroll={{ x: 'max-content' }} />
      </PageState>
    </Space>
  );
}