#ifndef MAIN_WINDOW_H
#define MAIN_WINDOW_H

#include <windows.h>
#include "ConfigStore.h"

// 创建可停靠、可自动收起的侧边栏窗体
BOOL MainWindowCreate(HINSTANCE instance, const AppConfig* config);
void MainWindowShow(void);
void MainWindowDestroy(void);
HWND MainWindowGetHandle(void);
// 唤醒已运行实例的主窗体（重复启动时调用）
void MainWindowActivateExisting(void);

#endif // MAIN_WINDOW_H
