import type { ThemeConfig } from 'antd';

/**
 * IndBank 正式前端 Ant Design v6 主题配置（去 AI 模板化 · 浅色金融级标尺）。
 * - 90–95% 中性暖白纸 (#f5f6f0) 与纯白表面 (#ffffff)，搭配 1px 精准墨绿灰细线；
 * - 锐利金融微圆角（外层 12px / 控件与按钮 8px / 小标签 6px），告别满屏大胶囊；
 * - 亮青柠 (#b6f24a) 收敛为唯一主操作色，深森林墨 (#0f2a1d) 与翡翠绿 (#1b6e3f) 承担文字与交互聚焦。
 */
export const userTheme: ThemeConfig = {
  token: {
    colorPrimary: '#1b6e3f',
    colorInfo: '#0b8a76',
    colorSuccess: '#12924f',
    colorWarning: '#c67d00',
    colorError: '#c93434',
    colorTextBase: '#0f2a1d',
    colorBgLayout: '#f5f6f0',
    colorBgContainer: '#ffffff',
    colorBorder: '#dde1d6',
    colorBorderSecondary: '#ebeee4',
    borderRadius: 8,
    borderRadiusLG: 12,
    borderRadiusSM: 6,
    fontSize: 14,
    fontFamily:
      '"HarmonyOS Sans SC", "PingFang SC", "Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans SC", system-ui, sans-serif',
    controlHeight: 38,
  },
  components: {
    Button: {
      colorPrimary: '#b6f24a',
      colorPrimaryHover: '#a6e538',
      colorPrimaryActive: '#93d424',
      primaryColor: '#0f2a1d',
      fontWeight: 600,
      borderRadius: 8,
      borderRadiusSM: 6,
      borderRadiusLG: 8,
      primaryShadow: 'none',
      defaultShadow: 'none',
      dangerShadow: 'none',
    },
    Card: {
      borderRadiusLG: 12,
      headerFontSize: 15,
      headerFontSizeSM: 14,
    },
    Table: {
      headerBg: '#f8f9f5',
      headerColor: '#5c6b61',
      rowHoverBg: '#f7faeF',
      borderColor: '#e8ebe1',
      cellPaddingBlock: 12,
      cellPaddingBlockMD: 11,
    },
    Menu: {
      itemBorderRadius: 8,
      subMenuItemBorderRadius: 8,
      itemSelectedBg: '#ecfad2',
      itemSelectedColor: '#0f2a1d',
      itemHoverBg: '#f1f4eb',
      itemColor: '#3f5247',
      itemHeight: 40,
      subMenuItemBg: 'transparent',
    },
    Tabs: {
      inkBarColor: '#1b6e3f',
      itemActiveColor: '#1b6e3f',
      itemSelectedColor: '#0f2a1d',
      itemHoverColor: '#1f4a33',
      titleFontSize: 14,
    },
    Input: {
      activeBorderColor: '#1b6e3f',
      hoverBorderColor: '#667a6e',
      activeShadow: '0 0 0 3px rgba(27, 110, 63, 0.12)',
      borderRadius: 8,
    },
    Select: {
      activeBorderColor: '#1b6e3f',
      hoverBorderColor: '#667a6e',
      activeOutlineColor: 'rgba(27, 110, 63, 0.12)',
      borderRadius: 8,
    },
    Modal: {
      borderRadiusLG: 12,
    },
    Alert: {
      borderRadiusLG: 10,
    },
    Tag: {
      borderRadiusSM: 6,
    },
  },
};

/**
 * 管理端「高密度浅色变体」主题（浅灰白侧栏 + 锐利 8px 控件 + 紧凑行距）。
 */
export const adminTheme: ThemeConfig = {
  ...userTheme,
  token: {
    ...userTheme.token,
    colorBgLayout: '#f2f4ef',
    borderRadius: 8,
    borderRadiusLG: 12,
    borderRadiusSM: 6,
    controlHeight: 36,
  },
  components: {
    ...userTheme.components,
    Button: {
      colorPrimary: '#b6f24a',
      colorPrimaryHover: '#a6e538',
      colorPrimaryActive: '#93d424',
      primaryColor: '#0f2a1d',
      fontWeight: 600,
      borderRadius: 8,
      borderRadiusSM: 6,
      borderRadiusLG: 8,
      primaryShadow: 'none',
      defaultShadow: 'none',
      dangerShadow: 'none',
    },
    Card: {
      borderRadiusLG: 12,
      headerFontSize: 14,
      headerFontSizeSM: 14,
    },
    Table: {
      headerBg: '#f6f8f4',
      headerColor: '#5c6b61',
      rowHoverBg: '#f7faef',
      borderColor: '#e4e8de',
      cellPaddingBlock: 10,
      cellPaddingBlockMD: 9,
      cellPaddingBlockSM: 8,
    },
    Menu: {
      itemBg: 'transparent',
      subMenuItemBg: 'transparent',
      itemSelectedBg: '#ecfad2',
      itemSelectedColor: '#0f2a1d',
      itemHoverBg: '#edf2e7',
      itemColor: '#3f5247',
      itemBorderRadius: 8,
      itemHeight: 36,
    },
  },
};
