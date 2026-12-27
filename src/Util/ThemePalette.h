#ifndef THEME_PALETTE_H
#define THEME_PALETTE_H

#include <windows.h>
#include "ConfigStore.h"

// 统一的界面主题调色板：主窗体、设置窗体、添加/重命名对话框共用，避免多处配色不一致
typedef struct ThemePalette {
    // 主窗体
    int CornerRadius;                  // 卡片/按钮圆角半径（逻辑像素）
    BOOL TitleLight;                   // TRUE = 浅色标题栏（深色文字）
    COLORREF WindowBackground;
    COLORREF WindowBackgroundBottom;
    COLORREF WindowBorder;
    COLORREF TitleBackground;
    COLORREF TitleBackgroundBottom;
    COLORREF TitleText;
    COLORREF TitleDivider;
    COLORREF AddButtonBackground;
    COLORREF AddButtonHover;
    COLORREF AddButtonText;
    COLORREF CardBackground;
    COLORREF CardBorder;
    COLORREF CardHoverBackground;
    COLORREF CardHoverBorder;
    COLORREF InfoText;
    COLORREF IconBackground;
    COLORREF AccentText;
    COLORREF EmptyText;
    COLORREF DeleteText;
    COLORREF DeleteHoverBackground;
    COLORREF DeleteHoverText;
    COLORREF ChevronText;
    COLORREF Track;
    COLORREF Thumb;
    COLORREF ThumbHover;

    // 对话框（设置窗体 / 添加 / 重命名）
    COLORREF DialogBackground;
    COLORREF DialogPanel;
    COLORREF DialogDivider;
    COLORREF DialogText;
    COLORREF DialogMuted;
} ThemePalette;

// 按比例混合两个颜色
COLORREF ThemeMixColor(COLORREF from, COLORREF to, double ratio);
// 主题默认强调色
COLORREF ThemeDefaultAccent(int theme);
// 根据配置（含自定义强调色）生成完整调色板
void ThemePaletteBuild(const AppConfig* config, ThemePalette* palette);

#endif // THEME_PALETTE_H
