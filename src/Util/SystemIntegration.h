#ifndef SYSTEM_INTEGRATION_H
#define SYSTEM_INTEGRATION_H

#include <windows.h>

typedef enum AutoStartState {
    AutoStartNotSet = 0,    // 未设置开机启动
    AutoStartMatches = 1,   // 已设置且指向当前 exe
    AutoStartOtherPath = 2  // 存在开机启动项但指向旧路径/其它路径
} AutoStartState;

// 查询开机启动项状态
AutoStartState SystemIntegrationQueryAutoStart(const wchar_t* exePath);
// 是否已设置"随系统启动"（HKCU\...\Run 中的 LiuyTools 项是否指向当前 exe）
BOOL SystemIntegrationIsAutoStartEnabled(const wchar_t* exePath);
// enable = TRUE 写入开机启动项；FALSE 移除
BOOL SystemIntegrationSetAutoStart(const wchar_t* exePath, BOOL enable);

// 是否已存在桌面快捷方式（桌面\LiuyTools.lnk）
BOOL SystemIntegrationIsDesktopShortcutEnabled(const wchar_t* exePath);
// enable = TRUE 创建桌面快捷方式；FALSE 删除
BOOL SystemIntegrationSetDesktopShortcut(const wchar_t* exePath, BOOL enable);

#endif // SYSTEM_INTEGRATION_H
