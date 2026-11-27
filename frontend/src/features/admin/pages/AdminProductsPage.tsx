import { useCallback, useState } from 'react';
import { App, Button, Form, Input, Modal, Select, Space, Switch, Tabs, Tag, Typography } from 'antd';
import type { TableProps } from 'antd';
import AmountText from '@/components/AmountText';
import QueryTableShell from '@/components/QueryTableShell';
import StatusTag from '@/components/StatusTag';
import { adminDepositsApi } from '@/features/deposits/api';
import { adminInvestApi } from '@/features/investments/api';
import { adminCardProductsApi } from '@/features/credit-cards/api';
import { adminPaymentsApi } from '@/features/payments/api';
import { BizError } from '@/services/http';
import { ratePercent } from '@/utils/rate';
import type {
  AdminCardProductItem,
  AdminDepositProductItem,
  AdminFundItem,
  AdminMerchantItem,
  AdminWealthProductItem,
} from '@/types/api';

/**
 * 基础数据维护（CP1–CP4 管理端）：商户 / 存款产品 / 理财产品 / 基金+净值 / 卡产品。
 * 停用不物理删除（BR-GEN-05）；调息/调收益只影响新合同新订单；全部写操作后端审计。
 */
export default function AdminProductsPage() {
  const { message } = App.useApp();
  const [tab, setTab] = useState('merchants');
  const [refreshKey, setRefreshKey] = useState(0);
  const bump = () => setRefreshKey((k) => k + 1);
  const [acting, setActing] = useState(false);

  // ---- 商户 ----
  const [mKeyword, setMKeyword] = useState('');
  const [mStatus, setMStatus] = useState<string | undefined>();
  const [mCreateOpen, setMCreateOpen] = useState(false);
  const [mName, setMName] = useState('');
  const [mCategory, setMCategory] = useState('');
  const merchantQuery = useCallback(
    (p: { page: number; size: number }) =>
      adminPaymentsApi.merchants({ ...p, keyword: mKeyword || undefined, status: mStatus }),
    [mKeyword, mStatus, refreshKey],
  );
  const createMerchant = async () => {
    if (!mName.trim() || !mCategory.trim()) return message.warning('名称与分类必填');
    setActing(true);
    try {
      await adminPaymentsApi.createMerchant({ merchant_name: mName.trim(), category: mCategory.trim() });
      message.success('商户已新增');
      setMCreateOpen(false);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '新增失败');
    } finally {
      setActing(false);
    }
  };
  const toggleMerchant = async (r: AdminMerchantItem) => {
    setActing(true);
    try {
      await adminPaymentsApi.updateMerchant(r.public_id, {
        status: r.status === 'ACTIVE' ? 'DISABLED' : 'ACTIVE',
      });
      message.success(r.status === 'ACTIVE' ? '已停用' : '已启用');
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    } finally {
      setActing(false);
    }
  };

  // ---- 存款产品 ----
  const [dCreateOpen, setDCreateOpen] = useState(false);
  const [dName, setDName] = useState('');
  const [dTerm, setDTerm] = useState<number>(12);
  const [dRate, setDRate] = useState('');
  const [dMin, setDMin] = useState('1000');
  const [dEdit, setDEdit] = useState<AdminDepositProductItem | null>(null);
  const [dEditRate, setDEditRate] = useState('');
  const depositQuery = useCallback(
    (p: { page: number; size: number }) => adminDepositsApi.products(p),
    [refreshKey],
  );
  const createDeposit = async () => {
    if (!dName.trim() || !dRate.trim()) return message.warning('名称与利率必填');
    setActing(true);
    try {
      await adminDepositsApi.createProduct({
        product_name: dName.trim(),
        term_months: dTerm,
        annual_rate: dRate.trim(),
        min_amount: dMin.trim() || undefined,
      });
      message.success('存款产品已新增');
      setDCreateOpen(false);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '新增失败');
    } finally {
      setActing(false);
    }
  };
  const saveDepositRate = async () => {
    if (!dEdit) return;
    setActing(true);
    try {
      await adminDepositsApi.updateProduct(dEdit.public_id, { annual_rate: dEditRate.trim() });
      message.success('已调息（只影响新合同，BR-DEP-06）');
      setDEdit(null);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '调息失败');
    } finally {
      setActing(false);
    }
  };
  const toggleDeposit = async (r: AdminDepositProductItem) => {
    setActing(true);
    try {
      await adminDepositsApi.updateProduct(r.public_id, {
        status: r.status === 'ACTIVE' ? 'DISABLED' : 'ACTIVE',
      });
      message.success(r.status === 'ACTIVE' ? '已停用' : '已启用');
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    } finally {
      setActing(false);
    }
  };

  // ---- 理财产品 ----
  const [wCreateOpen, setWCreateOpen] = useState(false);
  const [wName, setWName] = useState('');
  const [wRisk, setWRisk] = useState('R1');
  const [wTerm, setWTerm] = useState('90');
  const [wYield, setWYield] = useState('');
  const [wMin, setWMin] = useState('1000');
  const wealthQuery = useCallback(
    (p: { page: number; size: number }) => adminInvestApi.wealthProducts(p),
    [refreshKey],
  );
  const createWealth = async () => {
    if (!wName.trim() || !wYield.trim()) return message.warning('名称与预期年化必填');
    setActing(true);
    try {
      await adminInvestApi.createWealthProduct({
        product_name: wName.trim(),
        risk_level: wRisk,
        term_days: Number(wTerm),
        annual_yield: wYield.trim(),
        min_amount: wMin.trim(),
      });
      message.success('理财产品已新增');
      setWCreateOpen(false);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '新增失败');
    } finally {
      setActing(false);
    }
  };
  const toggleWealth = async (r: AdminWealthProductItem) => {
    setActing(true);
    try {
      await adminInvestApi.updateWealthProduct(r.public_id, {
        status: r.status === 'ON_SALE' ? 'OFF_SALE' : 'ON_SALE',
      });
      message.success(r.status === 'ON_SALE' ? '已下架' : '已上架');
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    } finally {
      setActing(false);
    }
  };

  // ---- 基金 + 净值 ----
  const [fCreateOpen, setFCreateOpen] = useState(false);
  const [fCode, setFCode] = useState('');
  const [fName, setFName] = useState('');
  const [fType, setFType] = useState('混合型');
  const [fRisk, setFRisk] = useState('R3');
  const [navFor, setNavFor] = useState<AdminFundItem | null>(null);
  const [navDate, setNavDate] = useState('');
  const [navValue, setNavValue] = useState('');
  const [navCorrection, setNavCorrection] = useState(false);
  const fundQuery = useCallback(
    (p: { page: number; size: number }) => adminInvestApi.funds(p),
    [refreshKey],
  );
  const createFund = async () => {
    if (!fCode.trim() || !fName.trim()) return message.warning('代码与名称必填');
    setActing(true);
    try {
      await adminInvestApi.createFund({
        fund_code: fCode.trim(),
        fund_name: fName.trim(),
        fund_type: fType,
        risk_level: fRisk,
      });
      message.success('基金已新增');
      setFCreateOpen(false);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '新增失败');
    } finally {
      setActing(false);
    }
  };
  const toggleFund = async (r: AdminFundItem) => {
    setActing(true);
    try {
      await adminInvestApi.updateFund(r.fund_code, {
        status: r.status === 'ACTIVE' ? 'DISABLED' : 'ACTIVE',
      });
      message.success(r.status === 'ACTIVE' ? '已停用' : '已启用');
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    } finally {
      setActing(false);
    }
  };
  const publishNav = async () => {
    if (!navFor) return;
    if (!/^\d{4}-\d{2}-\d{2}$/.test(navDate)) return message.warning('日期格式 YYYY-MM-DD');
    if (!navValue.trim()) return message.warning('净值必填');
    setActing(true);
    try {
      const r = await adminInvestApi.publishNav(navFor.fund_code, {
        nav_date: navDate,
        unit_nav: navValue.trim(),
        correction: navCorrection || undefined,
      });
      message.success(r.corrected ? '净值已更正（留痕审计）' : '净值已发布');
      setNavFor(null);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '发布失败');
    } finally {
      setActing(false);
    }
  };

  // ---- 卡产品 ----
  const [cCreateOpen, setCCreateOpen] = useState(false);
  const [cName, setCName] = useState('');
  const [cLevel, setCLevel] = useState('STANDARD');
  const [cMin, setCMin] = useState('5000');
  const [cMax, setCMax] = useState('20000');
  const [cFee, setCFee] = useState('');
  const cardQuery = useCallback(
    (p: { page: number; size: number }) => adminCardProductsApi.list(p),
    [refreshKey],
  );
  const createCard = async () => {
    if (!cName.trim() || !cFee.trim()) return message.warning('名称与年费规则必填');
    setActing(true);
    try {
      await adminCardProductsApi.create({
        product_name: cName.trim(),
        card_level: cLevel,
        credit_limit_min: cMin.trim(),
        credit_limit_max: cMax.trim(),
        annual_fee_rule: cFee.trim(),
      });
      message.success('卡产品已新增');
      setCCreateOpen(false);
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '新增失败');
    } finally {
      setActing(false);
    }
  };
  const toggleCard = async (r: AdminCardProductItem) => {
    setActing(true);
    try {
      await adminCardProductsApi.update(r.public_id, {
        status: r.status === 'ACTIVE' ? 'DISABLED' : 'ACTIVE',
      });
      message.success(r.status === 'ACTIVE' ? '已停用' : '已启用');
      bump();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '操作失败');
    } finally {
      setActing(false);
    }
  };

  const merchantColumns: TableProps<AdminMerchantItem>['columns'] = [
    { title: '商户', dataIndex: 'merchant_name' },
    { title: '分类', dataIndex: 'category', width: 100 },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    { title: '创建时间', dataIndex: 'created_at', width: 170 },
    {
      title: '操作',
      key: 'op',
      width: 100,
      render: (_, r) => (
        <Button size="small" danger={r.status === 'ACTIVE'} loading={acting} onClick={() => void toggleMerchant(r)}>
          {r.status === 'ACTIVE' ? '停用' : '启用'}
        </Button>
      ),
    },
  ];

  const depositColumns: TableProps<AdminDepositProductItem>['columns'] = [
    { title: '产品', dataIndex: 'product_name' },
    { title: '存期（月）', dataIndex: 'term_months', width: 90 },
    { title: '年利率', dataIndex: 'annual_rate', width: 90, render: (v: string) => ratePercent(v) },
    { title: '起存', dataIndex: 'min_amount', render: (v: string) => <AmountText value={v} /> },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '操作',
      key: 'op',
      width: 170,
      render: (_, r) => (
        <Space size={4}>
          <Button size="small" onClick={() => { setDEdit(r); setDEditRate(r.annual_rate); }}>
            调息
          </Button>
          <Button size="small" danger={r.status === 'ACTIVE'} loading={acting} onClick={() => void toggleDeposit(r)}>
            {r.status === 'ACTIVE' ? '停用' : '启用'}
          </Button>
        </Space>
      ),
    },
  ];

  const wealthColumns: TableProps<AdminWealthProductItem>['columns'] = [
    { title: '产品', dataIndex: 'product_name' },
    { title: '风险', dataIndex: 'risk_level', width: 70, render: (v: string) => <Tag>{v}</Tag> },
    { title: '期限（天）', dataIndex: 'term_days', width: 90 },
    { title: '预期年化', dataIndex: 'annual_yield', width: 90, render: (v: string) => ratePercent(v) },
    { title: '起购', dataIndex: 'min_amount', render: (v: string) => <AmountText value={v} /> },
    {
      title: '状态',
      dataIndex: 'status',
      width: 90,
      render: (v: string) => (v === 'ON_SALE' ? <Tag color="success">在售</Tag> : <Tag>下架</Tag>),
    },
    {
      title: '操作',
      key: 'op',
      width: 100,
      render: (_, r) => (
        <Button size="small" danger={r.status === 'ON_SALE'} loading={acting} onClick={() => void toggleWealth(r)}>
          {r.status === 'ON_SALE' ? '下架' : '上架'}
        </Button>
      ),
    },
  ];

  const fundColumns: TableProps<AdminFundItem>['columns'] = [
    { title: '代码', dataIndex: 'fund_code', width: 90 },
    { title: '名称', dataIndex: 'fund_name' },
    { title: '类型', dataIndex: 'fund_type', width: 90 },
    { title: '最新净值', dataIndex: 'latest_nav', width: 100, render: (v: string | null) => v ?? '—' },
    { title: '净值日期', dataIndex: 'nav_date', width: 110, render: (v: string | null) => v ?? '—' },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '操作',
      key: 'op',
      width: 180,
      render: (_, r) => (
        <Space size={4}>
          <Button size="small" onClick={() => { setNavFor(r); setNavDate(''); setNavValue(''); setNavCorrection(false); }}>
            发布净值
          </Button>
          <Button size="small" danger={r.status === 'ACTIVE'} loading={acting} onClick={() => void toggleFund(r)}>
            {r.status === 'ACTIVE' ? '停用' : '启用'}
          </Button>
        </Space>
      ),
    },
  ];

  const cardColumns: TableProps<AdminCardProductItem>['columns'] = [
    { title: '产品', dataIndex: 'product_name' },
    { title: '等级', dataIndex: 'card_level', width: 100 },
    {
      title: '额度范围',
      key: 'range',
      render: (_, r) => (
        <span>
          <AmountText value={r.credit_limit_min} /> – <AmountText value={r.credit_limit_max} />
        </span>
      ),
    },
    { title: '年费规则', dataIndex: 'annual_fee_rule', ellipsis: true },
    { title: '状态', dataIndex: 'status', width: 90, render: (v: string) => <StatusTag status={v} /> },
    {
      title: '操作',
      key: 'op',
      width: 100,
      render: (_, r) => (
        <Button size="small" danger={r.status === 'ACTIVE'} loading={acting} onClick={() => void toggleCard(r)}>
          {r.status === 'ACTIVE' ? '停用' : '启用'}
        </Button>
      ),
    },
  ];

  return (
    <Space orientation="vertical" size={16} style={{ width: '100%' }}>
      <div>
        <Typography.Title level={4} style={{ margin: 0 }}>
          基础数据维护
        </Typography.Title>
        <Typography.Paragraph type="secondary" style={{ margin: '4px 0 0' }}>
          商户 / 存款 / 理财 / 基金 / 卡产品；停用不删除；调息只影响新合同；全部操作留痕审计。
        </Typography.Paragraph>
      </div>
      <Tabs
        activeKey={tab}
        onChange={setTab}
        items={[
          {
            key: 'merchants',
            label: '商户',
            children: (
              <QueryTableShell<AdminMerchantItem>
                rowKey="public_id"
                columns={merchantColumns}
                query={merchantQuery}
                filterKey={`${mKeyword}|${mStatus ?? ''}`}
                filters={
                  <Space size={8} wrap>
                    <Input.Search
                      style={{ width: 200 }}
                      placeholder="商户名关键字"
                      allowClear
                      onSearch={setMKeyword}
                    />
                    <Select
                      style={{ width: 120 }}
                      allowClear
                      placeholder="全部状态"
                      value={mStatus}
                      onChange={setMStatus}
                      options={[
                        { value: 'ACTIVE', label: '正常' },
                        { value: 'DISABLED', label: '已停用' },
                      ]}
                    />
                  </Space>
                }
                toolbar={
                  <Button type="primary" onClick={() => { setMCreateOpen(true); setMName(''); setMCategory(''); }}>
                    新增商户
                  </Button>
                }
              />
            ),
          },
          {
            key: 'deposits',
            label: '存款产品',
            children: (
              <QueryTableShell<AdminDepositProductItem>
                rowKey="public_id"
                columns={depositColumns}
                query={depositQuery}
                toolbar={
                  <Button type="primary" onClick={() => { setDCreateOpen(true); setDName(''); setDRate(''); }}>
                    新增产品
                  </Button>
                }
              />
            ),
          },
          {
            key: 'wealth',
            label: '理财产品',
            children: (
              <QueryTableShell<AdminWealthProductItem>
                rowKey="public_id"
                columns={wealthColumns}
                query={wealthQuery}
                toolbar={
                  <Button type="primary" onClick={() => { setWCreateOpen(true); setWName(''); setWYield(''); }}>
                    新增产品
                  </Button>
                }
              />
            ),
          },
          {
            key: 'funds',
            label: '基金与净值',
            children: (
              <QueryTableShell<AdminFundItem>
                rowKey="fund_code"
                columns={fundColumns}
                query={fundQuery}
                toolbar={
                  <Button type="primary" onClick={() => { setFCreateOpen(true); setFCode(''); setFName(''); }}>
                    新增基金
                  </Button>
                }
              />
            ),
          },
          {
            key: 'cards',
            label: '卡产品',
            children: (
              <QueryTableShell<AdminCardProductItem>
                rowKey="public_id"
                columns={cardColumns}
                query={cardQuery}
                toolbar={
                  <Button type="primary" onClick={() => { setCCreateOpen(true); setCName(''); setCFee(''); }}>
                    新增卡产品
                  </Button>
                }
              />
            ),
          },
        ]}
      />

      <Modal title="新增商户" open={mCreateOpen} onCancel={() => setMCreateOpen(false)} onOk={() => void createMerchant()} confirmLoading={acting} destroyOnHidden>
        <Form layout="vertical">
          <Form.Item label="商户名称" required>
            <Input value={mName} maxLength={64} onChange={(e) => setMName(e.target.value)} />
          </Form.Item>
          <Form.Item label="分类" required>
            <Input value={mCategory} maxLength={32} placeholder="餐饮/零售/交通/娱乐/生活" onChange={(e) => setMCategory(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal title="新增存款产品" open={dCreateOpen} onCancel={() => setDCreateOpen(false)} onOk={() => void createDeposit()} confirmLoading={acting} destroyOnHidden>
        <Form layout="vertical">
          <Form.Item label="产品名称" required>
            <Input value={dName} maxLength={64} onChange={(e) => setDName(e.target.value)} />
          </Form.Item>
          <Form.Item label="存期" required>
            <Select value={dTerm} onChange={setDTerm} options={[3, 6, 12, 24, 36].map((m) => ({ value: m, label: `${m} 个月` }))} />
          </Form.Item>
          <Form.Item label="年利率（小数，如 0.015000 = 1.5%）" required>
            <Input value={dRate} placeholder="0.015000" onChange={(e) => setDRate(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="起存金额">
            <Input value={dMin} onChange={(e) => setDMin(e.target.value.trim())} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal title={`调息「${dEdit?.product_name ?? ''}」（只影响新合同）`} open={dEdit !== null} onCancel={() => setDEdit(null)} onOk={() => void saveDepositRate()} confirmLoading={acting} destroyOnHidden>
        <Form layout="vertical">
          <Form.Item label="新年利率（小数）" required>
            <Input value={dEditRate} onChange={(e) => setDEditRate(e.target.value.trim())} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal title="新增理财产品" open={wCreateOpen} onCancel={() => setWCreateOpen(false)} onOk={() => void createWealth()} confirmLoading={acting} destroyOnHidden>
        <Form layout="vertical">
          <Form.Item label="产品名称" required>
            <Input value={wName} maxLength={64} onChange={(e) => setWName(e.target.value)} />
          </Form.Item>
          <Form.Item label="风险等级" required>
            <Select value={wRisk} onChange={setWRisk} options={['R1', 'R2', 'R3'].map((r) => ({ value: r, label: r }))} />
          </Form.Item>
          <Form.Item label="期限（天）" required>
            <Input value={wTerm} onChange={(e) => setWTerm(e.target.value.replace(/\D/g, ''))} />
          </Form.Item>
          <Form.Item label="预期年化（小数，如 0.028000）" required>
            <Input value={wYield} placeholder="0.028000" onChange={(e) => setWYield(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="起购金额" required>
            <Input value={wMin} onChange={(e) => setWMin(e.target.value.trim())} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal title="新增基金" open={fCreateOpen} onCancel={() => setFCreateOpen(false)} onOk={() => void createFund()} confirmLoading={acting} destroyOnHidden>
        <Form layout="vertical">
          <Form.Item label="基金代码" required>
            <Input value={fCode} maxLength={16} onChange={(e) => setFCode(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="基金名称" required>
            <Input value={fName} maxLength={64} onChange={(e) => setFName(e.target.value)} />
          </Form.Item>
          <Form.Item label="类型" required>
            <Select value={fType} onChange={setFType} options={['混合型', '股票型', '指数型', '债券型', '货币型'].map((t) => ({ value: t, label: t }))} />
          </Form.Item>
          <Form.Item label="风险等级" required>
            <Select value={fRisk} onChange={setFRisk} options={['R1', 'R2', 'R3', 'R4', 'R5'].map((r) => ({ value: r, label: r }))} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal title={`发布净值 ${navFor?.fund_name ?? ''}`} open={navFor !== null} onCancel={() => setNavFor(null)} onOk={() => void publishNav()} confirmLoading={acting} destroyOnHidden>
        <Form layout="vertical">
          <Form.Item label="净值日期（不得晚于今天）" required>
            <Input value={navDate} placeholder="YYYY-MM-DD" onChange={(e) => setNavDate(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="单位净值（最多 6 位小数）" required>
            <Input value={navValue} placeholder="1.234500" onChange={(e) => setNavValue(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="更正已发布净值（留痕审计）">
            <Switch checked={navCorrection} onChange={setNavCorrection} />
          </Form.Item>
        </Form>
      </Modal>

      <Modal title="新增卡产品" open={cCreateOpen} onCancel={() => setCCreateOpen(false)} onOk={() => void createCard()} confirmLoading={acting} destroyOnHidden>
        <Form layout="vertical">
          <Form.Item label="产品名称" required>
            <Input value={cName} maxLength={64} onChange={(e) => setCName(e.target.value)} />
          </Form.Item>
          <Form.Item label="卡等级" required>
            <Select value={cLevel} onChange={setCLevel} options={['STANDARD', 'GOLD', 'PLATINUM'].map((l) => ({ value: l, label: l }))} />
          </Form.Item>
          <Form.Item label="额度下限" required>
            <Input value={cMin} onChange={(e) => setCMin(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="额度上限" required>
            <Input value={cMax} onChange={(e) => setCMax(e.target.value.trim())} />
          </Form.Item>
          <Form.Item label="年费规则" required>
            <Input value={cFee} maxLength={128} onChange={(e) => setCFee(e.target.value)} />
          </Form.Item>
        </Form>
      </Modal>
    </Space>
  );
}