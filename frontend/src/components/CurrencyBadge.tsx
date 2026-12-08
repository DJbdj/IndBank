/**
 * Wise 风格圆形矢量币种徽标组件（替代 Windows 下会退化为黑白字母的 Emoji 国旗）。
 * 纯内联几何 SVG，零外链、零额外依赖，支持 16px–40px 多尺寸清晰渲染。
 */
const CCY_META: Record<
  string,
  { bg: string; ring: string; fg: string; symbol: string; name: string }
> = {
  CNY: { bg: '#d92d20', ring: '#ffeb69', fg: '#ffffff', symbol: '¥', name: '人民币' },
  USD: { bg: '#16468c', ring: '#d92d20', fg: '#ffffff', symbol: '$', name: '美元' },
  EUR: { bg: '#1d44a8', ring: '#ffeb69', fg: '#ffffff', symbol: '€', name: '欧元' },
  JPY: { bg: '#ffffff', ring: '#d03238', fg: '#c81d25', symbol: '¥', name: '日元' },
  GBP: { bg: '#1b3570', ring: '#e04f54', fg: '#ffffff', symbol: '£', name: '英镑' },
  HKD: { bg: '#cf2929', ring: '#ffd7ef', fg: '#ffffff', symbol: 'HK', name: '港币' },
  BTC: { bg: '#f59e0b', ring: '#ffeb69', fg: '#ffffff', symbol: '₿', name: '比特币' },
  ETH: { bg: '#3b4f82', ring: '#a0e1e1', fg: '#ffffff', symbol: 'Ξ', name: '以太坊' },
  USDT: { bg: '#0e7c61', ring: '#9fe870', fg: '#ffffff', symbol: '₮', name: '泰达币' },
};

export default function CurrencyBadge({
  code,
  showName = false,
  size = 20,
}: {
  code: string;
  showName?: boolean;
  size?: number;
}) {
  const upper = code.toUpperCase();
  const meta = CCY_META[upper] ?? {
    bg: '#163300',
    ring: '#9fe870',
    fg: '#ffffff',
    symbol: upper.slice(0, 1) || '¤',
    name: upper,
  };
  const fontSize = meta.symbol.length > 1 ? 8.5 : 11.5;

  return (
    <span className="indbank-ccy-badge">
      <svg width={size} height={size} viewBox="0 0 24 24" aria-hidden="true">
        <circle cx="12" cy="12" r="11" fill={meta.bg} stroke={meta.ring} strokeWidth="1.6" />
        <text
          x="12"
          y="12.5"
          textAnchor="middle"
          dominantBaseline="central"
          fill={meta.fg}
          fontSize={fontSize}
          fontWeight="800"
          fontFamily='Inter, Bahnschrift, "Segoe UI", system-ui, sans-serif'
        >
          {meta.symbol}
        </text>
      </svg>
      <span>{upper}</span>
      {showName ? (
        <span style={{ fontWeight: 500, color: 'var(--ib-ink-3)', fontSize: 12.5 }}>{meta.name}</span>
      ) : null}
    </span>
  );
}
