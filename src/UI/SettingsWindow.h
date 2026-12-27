#ifndef SETTINGS_WINDOW_H
#define SETTINGS_WINDOW_H

#include <windows.h>
#include "ConfigStore.h"

// 显示设置窗体（选项卡：界面 / 设置）。
// 用户点击“确定”时，把修改后的配置写回 config 并返回 TRUE；取消返回 FALSE。
BOOL SettingsWindowShow(HINSTANCE instance, HWND owner, AppConfig* config);

#endif // SETTINGS_WINDOW_H
