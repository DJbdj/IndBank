import { useEffect, useRef } from 'react';
import * as echarts from 'echarts';
import type { EChartsOption } from 'echarts';

/**
 * echarts 原生封装（CP5/B8a）。
 * AGENTS §11：echarts-for-react@3.0.6 对 echarts@6.1.0 适配未验证——
 * 实测决策：不引适配层，直接用 echarts 6 原生 API（init/setOption/resize/dispose），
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
        color: ['#1b6e3f', '#2a9d8f', '#d98b00', '#5c6b61', '#95d426', '#4a7c9b'],
        animation: !reduced,
        animationDuration: reduced ? 0 : 480,
        animationEasing: 'cubicOut',
        ...option,
      },
      true,
    );
  }, [option]);

  return <div ref={ref} style={{ width: '100%', height }} />;
}