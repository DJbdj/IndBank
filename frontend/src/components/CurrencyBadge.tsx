/**
 * 矢量币种徽标组件（替代 Windows 下会退化为黑白字母的 Emoji 国旗）。
 * 纯内联几何 SVG，零外链、零额外依赖，全平台像素级锐利一致。
 */
const CCY_META: Record<
  string,
  { bg: string; fg: string; accent: string; symbol: string; name: string }
> = {
  CNY: { bg: '#fdf0f0', fg: '#b8252a', accent: '#e04f54', symbol: '¥', name: '人民币' },
  USD: { bg: '#eef4fb', fg: '#1b4f9c', accent: '#2f6ec4', symbol: '$', name: '美元' },
  EUR: { bg: '#eef3fc', fg: '#1f4199', accent: '#e0b422', symbol: '€', name: '欧元' },
  JPY: { bg: '#fbf2f3', fg: '#b52035', accent: '#d9384a', symbol: '¥', name: '日元' },
  GBP: { bg: '#eef2f9', fg: '#233b7a', accent: '#c9343c', symbol: '£', name: '英镑' },
  HKD: { bg: '#fdf1f4', fg: '#b22548', accent: '#da4a6d', symbol: 'HK', name: '港币' },
  BTC: { bg: '#fef6eb', fg: '#b86200', accent: '#e88b1a', symbol: '₿', name: '比特币' },
  ETH: { bg: '#f1f3f8', fg: '#39496e', accent: '#5f73a1', symbol: 'Ξ', name: '以太坊' },
  USDT: { bg: '#eef8f5', fg: '#12785c', accent: '#26a17b', symbol: '₮', name: '泰达币' },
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
    bg: '#eff1ea',
    fg: '#3f5247',
    accent: '#66756b',
    symbol: upper.slice(0, 1) || '¤',
    name: upper,
  };
  const fontSize = meta.symbol.length > 1 ? 8.5 : 11;

  return (
    <span className="indbank-ccy-badge">
      <svg
        width={size}
        height={size}
        viewBox="0 0 24 24"
        aria-hidden="true"
      >
        <circle cx="12" cy="12" r="11" fill={meta.bg} stroke={meta.accent} strokeWidth="1.2" strokeOpacity="0.45" />
        <text
          x="12"
          y="12.5"
          textAnchor="middle"
          dominantBaseline="central"
          fill={meta.fg}
          fontSize={fontSize}
          fontWeight="700"
          fontFamily='Bahnschrift, "Segoe UI", system-ui, sans-serif'
        >
          {meta.symbol}
        </text>
      </svg>
      <span>{upper}</span>
      {showName ? (
        <span style={{ fontWeight: 400, color: 'var(--ib-ink-3)', fontSize: 12 }}>{meta.name}</span>
      ) : null}
    </span>
  );
}
