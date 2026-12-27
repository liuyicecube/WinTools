#ifndef CONFIG_STORE_H
#define CONFIG_STORE_H

#include <windows.h>

typedef enum DockEdge {
    DockEdgeLeft = 0,
    DockEdgeRight = 1,
    DockEdgeTop = 2,
    DockEdgeBottom = 3
} DockEdge;

typedef enum ThemeStyle {
    ThemeClassic = 0,   // 老式 Windows 灰白界面
    ThemeWin7 = 1,      // Windows 7 界面
    ThemeWin11 = 2      // Windows 11 界面
} ThemeStyle;

typedef struct AppConfig {
    DockEdge Edge;     // 停靠边缘
    int PanelSize;     // 面板厚度（96 DPI 逻辑像素）
    int AutoHide;      // 1 = 鼠标离开后自动收起，0 = 固定显示
    int HideDelayMs;   // 鼠标离开后的收起延迟（毫秒）
    int AnimationMs;   // 滑入滑出动画时长（毫秒），0 = 无动画
    int Theme;         // 界面风格（ThemeStyle）
    int AccentColor;   // 主题强调色（COLORREF，0 = 跟随主题默认）
} AppConfig;

typedef enum ConfigLoadResult {
    ConfigLoadMissing = 0,  // 配置文件不存在（可安全写入默认值）
    ConfigLoadSuccess = 1,  // 读取成功
    ConfigLoadFailed = 2    // 文件存在但读取失败（禁止覆盖原文件）
} ConfigLoadResult;

void ConfigSetDefaults(AppConfig* config);
void ConfigClamp(AppConfig* config);
ConfigLoadResult ConfigLoad(AppConfig* config, const wchar_t* filePath);
BOOL ConfigSave(const AppConfig* config, const wchar_t* filePath);
const wchar_t* ConfigEdgeToText(DockEdge edge);
DockEdge ConfigEdgeFromText(const wchar_t* text);
const wchar_t* ConfigThemeToText(int theme);
int ConfigThemeFromText(const wchar_t* text);

#endif // CONFIG_STORE_H
