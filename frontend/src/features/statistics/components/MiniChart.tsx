import { useEffect, useRef } from 'react';
import * as echarts from 'echarts';
import type { EChartsOption } from 'echarts';

/**
 * echarts 原生封装（CP5/B8a），色板对齐 Wise 最新设计系统 Token。
 * AGENTS §11：直接用 echarts 6 原生 API（init/setOption/resize/dispose），
 * 不新增依赖、不降级 echarts。
 * 数值轴仅用于可视化；成交金额一律后端 Decimal 字符串（AGENTS §4）。
 */
export default function MiniChart({
  option,
  height = 300,
}: {
  option: EChartsOption;
  height?: number;
}) {
  const ref = useRef<HTMLDivElement>(null);
  const chartRef = useRef<echarts.ECharts | null>(null);

  useEffect(() => {
    if (!ref.current) return;
    const chart = echarts.init(ref.current);
    chartRef.current = chart;
    const onResize = () => chart.resize();
    window.addEventListener('resize', onResize);
    return () => {
      window.removeEventListener('resize', onResize);
      chart.dispose();
      chartRef.current = null;
    };
  }, []);

  useEffect(() => {
    if (!chartRef.current) return;
    const reduced =
      typeof window !== 'undefined' &&
      typeof window.matchMedia === 'function' &&
      window.matchMedia('(prefers-reduced-motion: reduce)').matches;
    chartRef.current.setOption(
      {
        color: ['#163300', '#2ead4b', '#0b4c72', '#df8700', '#0e4242', '#5d7079'],
        textStyle: {
          fontFamily: '"Inter", "HarmonyOS Sans SC", "PingFang SC", "Noto Sans SC", system-ui, sans-serif',
          color: '#454745',
        },
        animation: !reduced,
        animationDuration: reduced ? 0 : 420,
        animationEasing: 'cubicOut',
        ...option,
      },
      true,
    );
  }, [option]);

  return <div ref={ref} style={{ width: '100%', height }} />;
}
