import { useCallback, useEffect, useState } from 'react';
import { App, Button, Card, Space, Table, Tag, Typography } from 'antd';
import PageState from '@/components/PageState';
import { securityApi } from '@/features/security/api';
import { BizError } from '@/services/http';
import { formatDateTime } from '@/utils/format';
import type { PrivacyConsent } from '@/types/api';

/** 隐私与授权（FR-PROF-05）：条款文本 + 确认历史 + 确认当前版本 */
export default function PrivacyPanel() {
  const { message } = App.useApp();
  const [data, setData] = useState<PrivacyConsent | null>(null);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [submitting, setSubmitting] = useState(false);

  const load = useCallback(async () => {
    setLoading(true);
    setError(null);
    try {
      setData(await securityApi.privacy());
    } catch (e) {
      setData(null);
      setError(e instanceof BizError ? e.message : '加载失败，请稍后重试');
    } finally {
      setLoading(false);
    }
  }, []);

  useEffect(() => {
    void load();
  }, [load]);

  const consentedCurrent = data?.consents.some((c) => c.policy_version === data.current_version) ?? false;

  const onConsent = async () => {
    if (!data) return;
    setSubmitting(true);
    try {
      await securityApi.consent(data.current_version);
      message.success('已确认当前版本隐私条款');
      await load();
    } catch (e) {
      message.error(e instanceof BizError ? e.message : '确认失败');
    } finally {
      setSubmitting(false);
    }
  };

  return (
    <PageState loading={loading} error={error} onRetry={() => void load()}>
      <Space orientation="vertical" size={16} style={{ width: '100%' }}>
        <Card size="small" title={`隐私与授权说明（当前版本 ${data?.current_version ?? '—'}）`}>
          <Typography.Paragraph style={{ whiteSpace: 'pre-line', marginBottom: 12 }}>
            {data?.policy_text}
          </Typography.Paragraph>
          {consentedCurrent ? (
            <Tag color="success">已确认当前版本</Tag>
          ) : (
            <Button type="primary" loading={submitting} onClick={() => void onConsent()}>
              确认当前版本
            </Button>
          )}
        </Card>
        <Card size="small" title="我的确认历史">
          <Table
            rowKey={(r) => `${r.policy_version}-${r.consented_at}`}
            size="medium"
            pagination={false}
            dataSource={data?.consents ?? []}
            columns={[
              { title: '版本', dataIndex: 'policy_version', width: 120 },
              { title: '确认时间', dataIndex: 'consented_at', render: (v: string) => formatDateTime(v) },
            ]}
          />
        </Card>
      </Space>
    </PageState>
  );
}