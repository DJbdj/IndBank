import { useCallback, useState } from 'react';
import {
  App,
  Button,
  Form,
  Input,
  Modal,
  Select,
  Space,
  Switch,
  Table,
  Tabs,
  Tag,
  Typography,
} from 'antd';
import type { TableProps } from 'antd';
import PageState from '@/components/PageState';
import QueryTableShell from '@/components/QueryTableShell';
import { adminMarketApi } from '@/features/admin/marketApi';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type {
  AdminCryptoAssetItem,
  AdminFxBatchItem,
  AdminWalletItem,
  MarketSourceItem,
  SystemConfigItem,
} from '@/types/api';

/**
 * 行情与系统管理（CP6–8 管理端）：外汇批次（采集/手动发布/波动确认）、
 * 加密资产（启停/手动价）、演示钱包、数据源、系统参数。
 */
export default function AdminMarketPage() {
  const { message, modal } = App.useApp();
  const [tab, setTab] = useState('fx');
  const [refreshKey, setRefreshKey] = useState(0);
  const bump = () => setRefreshKey((k) => k + 1);
  const [acting, setActing] = useState(false);

  // ---- 外汇批次 ----
  const [fxStatus, setFxStatus] = useState<string | undefined>();
  const [manualOpen, setManualOpen] = useState(false);
  const [mUsdBuy, setMUsdBuy] = useState('');
  const [mUsdSell, setMUsdSell] = useState('');
  const [mUsdConv, setMUsdConv] = useState('');
  const [mRemark, setMRemark] = useState('');
  const fxQuery = useCallback(
    (p: { page: number; size: number }) => adminMarketApi.fxBatches({ ...p, status: fxStatus }),
    [fxStatus, refreshKey],
  );
  const collect = async () => {
    setActing(true);
    try {
      const r = await adminMarketApi.collectFx();
      // CP10：区分「源端未发新批」与「抓取失败」——原先一律提示「无新批次」，
      // 管理员无法判断是中行没更新还是链路故障。
      if (r.collected) {
        message.success(
          r.reason === 'need_confirm'
            ? `已采集批次 ${r.batch_id}：波动超阈值，请在列表中确认激活`
            : `采集成功：批次 ${r.batch_id}（源端 ${r.source_published_at}）`,
        );
      } else if (r.reason === 'duplicate') {
        message.info(
          `中行暂未发布新批（源端最新 ${r.source_published_at} 已采集）。牌价过期时可用「手动发布」兜底。`,
        );
      } else {
        message.error(`采集失败：${r.reason_text}`);
      }
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '采集失败');
    } finally {
      setActing(false);
    }
  };
  const confirmBatch = (r: AdminFxBatchItem) => {
    modal.confirm({
      title: '确认激活该波动批次？',
      content: `批次 ${r.batch_id}（${r.published_at}）波动超阈值，确认后成为当前有效牌价。`,
      okText: '确认激活',
      onOk: async () => {
        try {
          await adminMarketApi.confirmFxBatch(r.batch_id);
          message.success('已激活');
          bump();
        } catch (e) {
          message.error(e instanceof BizError ? e.message : '确认失败');
        }
      },
    });
  };
  const publishManual = async () => {
    for (const v of [mUsdBuy, mUsdSell, mUsdConv]) {
      if (!/^\d{1,10}(\.\d{1,8})?$/.test(v) || /^0(\.0+)?$/.test(v))
        return message.warning('价格须为大于 0 的数字（每 100 外币源值）');
    }
    setActing(true);
    try {
      await adminMarketApi.publishFxManual({
        items: [
          { currency_code: 'USD', spot_buy: mUsdBuy, spot_sell: mUsdSell, boc_conversion: mUsdConv },
        ],
        remark: mRemark || undefined,
      });
      message.success('备用牌价已发布（USD）');
      setManualOpen(false);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '发布失败');
    } finally {
      setActing(false);
    }
  };

  // ---- 加密资产 ----
  const [assets, setAssets] = useState<AdminCryptoAssetItem[]>([]);
  const [assetsLoading, setAssetsLoading] = useState(false);
  const [assetsError, setAssetsError] = useState<string | null>(null);
  const [priceFor, setPriceFor] = useState<AdminCryptoAssetItem | null>(null);
  const [usdPrice, setUsdPrice] = useState('');
  const loadAssets = useCallback(async () => {
    setAssetsLoading(true);
    setAssetsError(null);
    try {
      const r = await adminMarketApi.cryptoAssets();
      setAssets(r.list);
    } catch (e) {
      setAssetsError(e instanceof BizError ? e.message : '加载失败');
    } finally {
      setAssetsLoading(false);
    }
  }, []);
  const toggleAsset = async (r: AdminCryptoAssetItem, active: boolean) => {
    try {
      await adminMarketApi.updateCryptoAsset(r.asset_code, active);
      message.success(active ? '已启用' : '已停用');
      void loadAssets();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    }
  };
  const publishPrice = async () => {
    if (!priceFor) return;
    if (!/^\d{1,16}(\.\d{1,8})?$/.test(usdPrice) || /^0(\.0+)?$/.test(usdPrice))
      return message.warning('价格须为大于 0 的数字');
    setActing(true);
    try {
      const r = await adminMarketApi.publishCryptoPrice({
        asset_code: priceFor.asset_code,
        usd_price: usdPrice,
      });
      message.success(`已发布：CNY 参考价 ${r.cny_reference_price}`);
      setPriceFor(null);
      void loadAssets();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '发布失败');
    } finally {
      setActing(false);
    }
  };

  // ---- 钱包 ----
  const [wallets, setWallets] = useState<AdminWalletItem[]>([]);
  const [walletsLoading, setWalletsLoading] = useState(false);
  const [walletCreateOpen, setWalletCreateOpen] = useState(false);
  const [wAsset, setWAsset] = useState('BTC');
  const [wNetwork, setWNetwork] = useState('Bitcoin');
  const [wAddress, setWAddress] = useState('');
  const [wLabel, setWLabel] = useState('');
  const loadWallets = useCallback(async () => {
    setWalletsLoading(true);
    try {
      const r = await adminMarketApi.wallets();
      setWallets(r.list);
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '加载失败');
    } finally {
      setWalletsLoading(false);
    }
  }, [message]);
  const createWallet = async () => {
    if (!wAddress.trim()) return message.warning('地址必填');
    setActing(true);
    try {
      await adminMarketApi.createWallet({
        asset_code: wAsset,
        network: wNetwork,
        address: wAddress.trim(),
        label: wLabel || undefined,
      });
      message.success('演示地址已新增');
      setWalletCreateOpen(false);
      void loadWallets();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '新增失败');
    } finally {
      setActing(false);
    }
  };
  const toggleWallet = async (r: AdminWalletItem) => {
    try {
      await adminMarketApi.updateWallet(r.address_id, {
        status: r.status === 'ACTIVE' ? 'DISABLED' : 'ACTIVE',
      });
      message.success('已更新');
      void loadWallets();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    }
  };

  // ---- 数据源 ----
  const [sources, setSources] = useState<MarketSourceItem[]>([]);
  const [sourcesLoading, setSourcesLoading] = useState(false);
  const loadSources = useCallback(async () => {
    setSourcesLoading(true);
    try {
      const r = await adminMarketApi.sources();
      setSources(r.list);
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '加载失败');
    } finally {
      setSourcesLoading(false);
    }
  }, [message]);
  const toggleSource = async (r: MarketSourceItem, active: boolean) => {
    try {
      await adminMarketApi.updateSource(r.source_id, active ? 'ACTIVE' : 'DISABLED');
      message.success('已更新');
      void loadSources();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    }
  };

  // ---- 系统参数 ----
  const [configs, setConfigs] = useState<SystemConfigItem[]>([]);
  const [configLoading, setConfigLoading] = useState(false);
  const [editConfig, setEditConfig] = useState<SystemConfigItem | null>(null);
  const [configValue, setConfigValue] = useState('');
  const loadConfigs = useCallback(async () => {
    setConfigLoading(true);
    try {
      const r = await adminMarketApi.systemConfig();
      setConfigs(r.list);
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '加载失败');
    } finally {
      setConfigLoading(false);
    }
  }, [message]);
  const saveConfig = async () => {
    if (!editConfig) return;
    setActing(true);
    try {
      await adminMarketApi.updateConfig(editConfig.config_key, configValue.trim());
      message.success('参数已更新（留痕审计）');
      setEditConfig(null);
      void loadConfigs();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '更新失败');
    } finally {
      setActing(false);
    }
  };

  const onTabChange = (k: string) => {
    setTab(k);
    if (k === 'crypto') void loadAssets();
    if (k === 'wallets') void loadWallets();
    if (k === 'sources') void loadSources();
    if (k === 'config') void loadConfigs();
  };

  const fxColumns: TableProps<AdminFxBatchItem>['columns'] = [
    { title: '批次', dataIndex: 'batch_id', width: 70 },
    {
      title: '来源',
      dataIndex: 'source_type',
      width: 100,
      render: (v: string) => (v === 'auto_boc' ? '中行自动' : '管理员手动'),
    },
    { title: '发布时间', dataIndex: 'published_at', width: 170 },
    { title: '采集时间', dataIndex: 'collected_at', width: 170 },
    {
      title: '状态',
      dataIndex: 'status',
      width: 100,
      render: (v: string) =>
        v === 'active' ? <Tag color="success">有效</Tag> : v === 'draft' ? <Tag color="gold">待确认</Tag> : <Tag>已替换</Tag>,
    },
    {
      title: '操作',
      key: 'op',
      width: 110,
      render: (_, r) =>
        r.need_confirm && r.status === 'draft' ? (
          <Button size="small" type="primary" onClick={() => confirmBatch(r)}>
            波动确认
          </Button>
        ) : null,
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          行情与系统管理
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          外汇牌价（自动采集+手动兜底+波动确认）/ 加密资产与手动价 / 演示钱包 / 数据源 / 系统参数。
        </Typography.Paragraph>
      </div>
      <Tabs
        activeKey={tab}
        onChange={onTabChange}
        items={[
          {
            key: 'fx',
            label: '外汇牌价',
            children: (
              <QueryTableShell<AdminFxBatchItem>
                rowKey="batch_id"
                columns={fxColumns}
                query={fxQuery}
                filterKey={fxStatus ?? ''}
                filters={
                  <Select
                    style={{ width: 130 }}
                    allowClear
                    placeholder="全部状态"
                    value={fxStatus}
                    onChange={setFxStatus}
                    options={[
                      { value: 'active', label: '有效' },
                      { value: 'draft', label: '待确认' },
                      { value: 'superseded', label: '已替换' },
                    ]}
                  />
                }
                toolbar={
                  <Space>
                    <Button loading={acting} onClick={() => void collect()}>
                      立即采集
                    </Button>
                    <Button
                      type="primary"
                      onClick={() => {
                        setManualOpen(true);
                        setMUsdBuy('');
                        setMUsdSell('');
                        setMUsdConv('');
                        setMRemark('');
                      }}
                    >
                      手动发布
                    </Button>
                  </Space>
                }
              />
            ),
          },
          {
            key: 'crypto',
            label: '加密资产',
            children: (
              <PageState loading={assetsLoading} error={assetsError} onRetry={loadAssets}>
                <Table<AdminCryptoAssetItem>
                  rowKey="asset_code"
                  dataSource={assets}
                  pagination={false}
                  size="medium"
                  scroll={{ x: 'max-content' }}
                  columns={[
                    { title: '代码', dataIndex: 'asset_code', width: 80 },
                    { title: '名称', dataIndex: 'asset_name', width: 100 },
                    { title: '最新 USD', dataIndex: 'latest_usd', render: (v: string | null) => v ?? '—' },
                    { title: '最新 CNY', dataIndex: 'latest_cny', render: (v: string | null) => v ?? '—' },
                    {
                      title: '采集时间',
                      dataIndex: 'collected_at',
                      width: 170,
                      render: (v: string | null) => formatDateTime(v),
                    },
                    {
                      title: '启用',
                      dataIndex: 'is_active',
                      width: 80,
                      render: (v: boolean, r) => (
                        <Switch size="small" checked={v} onChange={(c) => void toggleAsset(r, c)} />
                      ),
                    },
                    {
                      title: '操作',
                      key: 'op',
                      width: 110,
                      render: (_, r) => (
                        <Button
                          size="small"
                          onClick={() => {
                            setPriceFor(r);
                            setUsdPrice('');
                          }}
                        >
                          发布价格
                        </Button>
                      ),
                    },
                  ]}
                />
              </PageState>
            ),
          },
          {
            key: 'wallets',
            label: '演示钱包',
            children: (
              <PageState loading={walletsLoading} onRetry={loadWallets}>
                <Space orientation="vertical" size={8} style={{ width: '100%' }}>
                  <Button
                    type="primary"
                    onClick={() => {
                      setWalletCreateOpen(true);
                      setWAddress('');
                      setWLabel('');
                    }}
                  >
                    新增地址
                  </Button>
                  <Table<AdminWalletItem>
                    rowKey="address_id"
                    dataSource={wallets}
                    pagination={false}
                    size="small"
                    scroll={{ x: 'max-content' }}
                    columns={[
                      { title: '资产', dataIndex: 'asset_code', width: 70 },
                      { title: '网络', dataIndex: 'network', width: 100 },
                      { title: '地址', dataIndex: 'address', ellipsis: true },
                      { title: '标签', dataIndex: 'label', width: 160 },
                      {
                        title: '状态',
                        dataIndex: 'status',
                        width: 90,
                        render: (v: string) => (v === 'ACTIVE' ? <Tag color="success">正常</Tag> : <Tag>停用</Tag>),
                      },
                      {
                        title: '操作',
                        key: 'op',
                        width: 90,
                        render: (_, r) => (
                          <Button size="small" danger={r.status === 'ACTIVE'} onClick={() => void toggleWallet(r)}>
                            {r.status === 'ACTIVE' ? '停用' : '启用'}
                          </Button>
                        ),
                      },
                    ]}
                  />
                </Space>
              </PageState>
            ),
          },
          {
            key: 'sources',
            label: '数据源',
            children: (
              <PageState loading={sourcesLoading} onRetry={loadSources}>
                <Table<MarketSourceItem>
                  rowKey="source_id"
                  dataSource={sources}
                  pagination={false}
                  size="medium"
                  columns={[
                    { title: '名称', dataIndex: 'source_name' },
                    { title: '类型', dataIndex: 'source_type', width: 90 },
                    { title: 'URL', dataIndex: 'url', ellipsis: true },
                    {
                      title: '启用',
                      dataIndex: 'status',
                      width: 80,
                      render: (v: string, r) => (
                        <Switch
                          size="small"
                          checked={v === 'ACTIVE'}
                          onChange={(c) => void toggleSource(r, c)}
                        />
                      ),
                    },
                  ]}
                />
              </PageState>
            ),
          },
          {
            key: 'config',
            label: '系统参数',
            children: (
              <PageState loading={configLoading} onRetry={loadConfigs}>
                <Table<SystemConfigItem>
                  rowKey="config_key"
                  dataSource={configs}
                  pagination={false}
                  size="small"
                  scroll={{ x: 'max-content' }}
                  columns={[
                    { title: '参数', dataIndex: 'config_key', width: 220 },
                    { title: '值', dataIndex: 'config_value', width: 120 },
                    { title: '类型', dataIndex: 'value_type', width: 90 },
                    { title: '范围', dataIndex: 'value_range', width: 100 },
                    { title: '说明', dataIndex: 'description', ellipsis: true },
                    {
                      title: '操作',
                      key: 'op',
                      width: 80,
                      render: (_, r) =>
                        r.value_range !== '固定' ? (
                          <Button
                            size="small"
                            onClick={() => {
                              setEditConfig(r);
                              setConfigValue(r.config_value);
                            }}
                          >
                            调整
                          </Button>
                        ) : null,
                    },
                  ]}
                />
              </PageState>
            ),
          },
        ]}
      />

      <Modal
        title="手动发布备用牌价（USD，每 100 外币源值）"
        open={manualOpen}
        onCancel={() => setManualOpen(false)}
        onOk={() => void publishManual()}
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="现汇买入价" required>
            <Input value={mUsdBuy} placeholder="664.44" onChange={(e) => setMUsdBuy(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="现汇卖出价" required>
            <Input value={mUsdSell} placeholder="667.23" onChange={(e) => setMUsdSell(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="中行折算价" required>
            <Input value={mUsdConv} placeholder="670.75" onChange={(e) => setMUsdConv(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="备注">
            <Input value={mRemark} maxLength={255} onChange={(e) => setMRemark(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title={`发布 ${priceFor?.asset_code ?? ''} 备用价（USD）`}
        open={priceFor !== null}
        onCancel={() => setPriceFor(null)}
        onOk={() => void publishPrice()}
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="USD 价格（CNY 参考价按中行折算价自动换算）" required>
            <Input value={usdPrice} placeholder="61471.00" onChange={(e) => setUsdPrice(e.target.value.trim())} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title="新增演示地址"
        open={walletCreateOpen}
        onCancel={() => setWalletCreateOpen(false)}
        onOk={() => void createWallet()}
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="资产" required>
            <Select
              value={wAsset}
              onChange={(v) => {
                setWAsset(v);
                setWNetwork(v === 'BTC' ? 'Bitcoin' : 'Ethereum');
              }}
              options={[
                { value: 'BTC', label: 'BTC' },
                { value: 'ETH', label: 'ETH' },
              ]}
            />
          </Form.Item>
          <Form.Item label="网络" required>
            <Select
              value={wNetwork}
              onChange={setWNetwork}
              options={[
                { value: 'Bitcoin', label: 'Bitcoin' },
                { value: 'Ethereum', label: 'Ethereum' },
              ]}
            />
          </Form.Item>
          <Form.Item label="公开地址（按网络校验格式）" required>
            <Input value={wAddress} onChange={(e) => setWAddress(e.target.value)} />
          </Form.Item>
          <Form.Item label="标签">
            <Input value={wLabel} maxLength={64} onChange={(e) => setWLabel(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal
        title={`调整参数 ${editConfig?.config_key ?? ''}（范围 ${editConfig?.value_range ?? ''}）`}
        open={editConfig !== null}
        onCancel={() => setEditConfig(null)}
        onOk={() => void saveConfig()}
        confirmLoading={acting}
        destroyOnHidden
      >
        <Form layout="vertical">
          <Form.Item label="新值" required>
            <Input value={configValue} onChange={(e) => setConfigValue(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}