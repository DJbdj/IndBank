import { useCallback, useEffect, useState } from 'react';
import {
  Alert,
  App,
  Button,
  Card,
  Form,
  Input,
  Modal,
  Select,
  Space,
  Tag,
  Typography,
} from 'antd';
import type { TableProps } from 'antd';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import { useConfirmAction } from '@/components/ConfirmAction';
import { cryptoApi } from '@/features/crypto/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { CryptoNetworkItem, UserWalletChangeItem, UserWalletItem } from '@/types/api';

/**
 * CP11 我的钱包：用户自有收款地址（每用户每资产每链一个）。
 * 添加/修改均走 WALLET_CHANGE 审核（管理员审核工作台），
 * 审核通过才生效；在途申请以 Tag 展示，重复提交 40901。
 * 地址仅公开信息，不涉及私钥（BR-CR-05）。
 */
export default function MyWalletsPanel({ networks }: { networks: CryptoNetworkItem[] }) {
  const { message } = App.useApp();
  const confirm = useConfirmAction();
  const [wallets, setWallets] = useState<UserWalletItem[]>([]);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [refreshKey, setRefreshKey] = useState(0);
  const [acting, setActing] = useState(false);

  // 添加/修改 Modal 状态
  const [addOpen, setAddOpen] = useState(false);
  const [editFor, setEditFor] = useState<UserWalletItem | null>(null);
  const [assetCode, setAssetCode] = useState<string>();
  const [network, setNetwork] = useState<string>();
  const [address, setAddress] = useState('');
  const [label, setLabel] = useState('');

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      const r = await cryptoApi.myWallets();
      setWallets(r.list);
    } catch (e) {
      setError(e instanceof BizError ? e.message : '加载失败');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const appQuery = useCallback(
    (p: { page: number; size: number }) => cryptoApi.myWalletApplications(p),
    [refreshKey],
  );

  const assetOptions = Array.from(new Set(networks.map((n) => n.asset_code))).map((a) => ({
    value: a,
    label: a,
  }));
  const chainOptions = networks
    .filter((n) => n.asset_code === assetCode)
    .map((n) => ({ value: n.network_code, label: `${n.network_name}（${n.network_code}）` }));

  const openAdd = () => {
    setAddOpen(true);
    setAssetCode(undefined);
    setNetwork(undefined);
    setAddress('');
    setLabel('');
  };
  const openEdit = (w: UserWalletItem) => {
    setEditFor(w);
    setAddress('');
    setLabel(w.label ?? '');
  };

  const submitAdd = () => {
    if (!assetCode) return message.warning('请选择资产');
    if (!network) return message.warning('请选择交易链');
    if (address.trim().length < 8) return message.warning('请输入有效钱包地址');
    confirm({
      title: '提交钱包添加申请？',
      okText: '提交申请',
      content: (
        <Space orientation="vertical" size={4}>
          <span>资产/链：{assetCode} / {network}</span>
          <span>地址：{address.trim()}</span>
          <span>添加需管理员审核通过后生效（仅公开地址，不涉及私钥）。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await cryptoApi.addWallet({
            asset_code: assetCode,
            network,
            address: address.trim(),
            label: label.trim() || undefined,
          });
          message.success(`申请已提交：${r.application_no}，等待管理员审核`);
          setAddOpen(false);
          setRefreshKey((k) => k + 1);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '提交失败');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const submitEdit = () => {
    if (!editFor) return;
    const newAddress = address.trim();
    if (newAddress.length < 8) return message.warning('请输入有效新地址');
    if (newAddress === editFor.address && (label.trim() || '') === (editFor.label ?? ''))
      return message.warning('新地址与标签均未变化');
    confirm({
      title: '提交钱包地址修改申请？',
      okText: '提交申请',
      content: (
        <Space orientation="vertical" size={4}>
          <span>资产/链：{editFor.asset_code} / {editFor.network}</span>
          <span>旧地址：{editFor.address}</span>
          <span>新地址：{newAddress}</span>
          <span>修改需管理员审核通过后生效；审核期间原地址继续展示。</span>
        </Space>
      ),
      onOk: async () => {
        setActing(true);
        try {
          const r = await cryptoApi.changeWallet(editFor.public_id, {
            new_address: newAddress,
            label: label.trim() || undefined,
          });
          message.success(`申请已提交：${r.application_no}，等待管理员审核`);
          setEditFor(null);
          setRefreshKey((k) => k + 1);
          void load();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '提交失败');
        } finally {
          setActing(false);
        }
      },
    });
  };

  const appColumns: TableProps<UserWalletChangeItem>['columns'] = [
    { title: '申请号', dataIndex: 'application_no', width: 170 },
    {
      title: '类型',
      dataIndex: 'change_type',
      width: 80,
      render: (v: string) => (v === 'ADD' ? '添加' : '修改'),
    },
    { title: '资产', dataIndex: 'asset_code', width: 70 },
    { title: '链', dataIndex: 'network', width: 100 },
    { title: '新地址', dataIndex: 'new_address', ellipsis: true },
    {
      title: '状态',
      dataIndex: 'status',
      width: 90,
      render: (v: string) =>
        v === 'PENDING' ? <Tag color="gold">待审核</Tag>
        : v === 'APPROVED' ? <Tag color="success">已通过</Tag>
        : <Tag color="error">已驳回</Tag>,
    },
    {
      title: '驳回理由',
      dataIndex: 'reject_reason',
      ellipsis: true,
      render: (v: string | null) => v ?? '—',
    },
    { title: '申请时间', dataIndex: 'applied_at', width: 170, render: (v: string) => formatDateTime(v) },
  ];

  return (
    <Space orientation="vertical" size={12} style={{ width: '100%' }}>
      <Alert
        type="info"
        showIcon
        title="我的收款钱包（仅公开地址，不涉及私钥）"
        description="添加/修改地址均需管理员审核通过后生效；每资产每链一个地址。"
      />
      <PageState loading={loading} error={error} onRetry={load}>
        <Space orientation="vertical" size={8} style={{ width: '100%' }}>
          <Button type="primary" onClick={openAdd}>添加钱包</Button>
          {wallets.length === 0 && !loading ? (
            <Typography.Text type="secondary">暂无钱包，点「添加钱包」提交申请。</Typography.Text>
          ) : null}
          {wallets.map((w) => (
            <Card
              key={w.public_id}
              size="small"
              title={`${w.asset_name}（${w.network_name}）`}
              extra={
                <Space size={4}>
                  {w.pending ? <Tag color="gold">修改审核中</Tag> : null}
                  <Button size="small" disabled={!!w.pending} onClick={() => openEdit(w)}>
                    修改地址
                  </Button>
                </Space>
              }
            >
              <Space orientation="vertical" size={4}>
                <Typography.Text code copyable={{ text: w.address }}>{w.address}</Typography.Text>
                {w.label ? <Typography.Text type="secondary">{w.label}</Typography.Text> : null}
                {w.pending ? (
                  <Typography.Text type="warning" style={{ fontSize: 12 }}>
                    在途新地址：{w.pending.new_address}（{formatDateTime(w.pending.applied_at)} 提交）
                  </Typography.Text>
                ) : null}
              </Space>
            </Card>
          ))}
        </Space>
      </PageState>

      <Typography.Title level={5} style={{ margin: '8px 0 0' }}>申请记录</Typography.Title>
      <QueryTableShell<UserWalletChangeItem>
        rowKey="public_id"
        columns={appColumns}
        query={appQuery}
        filterKey={String(refreshKey)}
        emptyText="暂无钱包申请"
      />

      <Modal
        title="添加钱包（需审核）"
        open={addOpen}
        onCancel={() => setAddOpen(false)}
        onOk={submitAdd}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="资产" required>
            <Select
              placeholder="选择资产"
              value={assetCode}
              onChange={(v) => { setAssetCode(v); setNetwork(undefined); }}
              options={assetOptions}
            />
          </Form.Item>
          <Form.Item label="交易链" required>
            <Select
              placeholder="选择交易链"
              value={network}
              onChange={setNetwork}
              options={chainOptions}
              disabled={!assetCode}
            />
          </Form.Item>
          <Form.Item label="钱包地址（公开地址）" required>
            <Input value={address} placeholder="Bitcoin: 1/3/bc1 开头；Ethereum: 0x+40位hex" onChange={(e) => setAddress(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="标签（可选）">
            <Input value={label} maxLength={64} placeholder="如：我的收款地址" onChange={(e) => setLabel(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title={`修改 ${editFor?.asset_code ?? ''} / ${editFor?.network ?? ''} 钱包地址（需审核）`}
        open={editFor !== null}
        onCancel={() => setEditFor(null)}
        onOk={submitEdit}
        okText="下一步：确认"
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="当前地址">
            <Typography.Text code>{editFor?.address}</Typography.Text>
          </Form.Item>
          <Form.Item label="新地址" required>
            <Input value={address} placeholder="输入新钱包地址" onChange={(e) => setAddress(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="标签（可选）">
            <Input value={label} maxLength={64} onChange={(e) => setLabel(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}