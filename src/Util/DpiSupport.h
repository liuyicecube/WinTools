#ifndef DPI_SUPPORT_H
#define DPI_SUPPORT_H

#include <windows.h>

// 开启 DPI 感知：优先 Per-Monitor V2（Windows 10 1703+），
// 旧系统（Windows 7/8/8.1）自动回退为系统 DPI 感知
void DpiSupportEnable(void);

// 获取窗口 DPI：Windows 10 1607+ 使用 GetDpiForWindow，
// 旧系统回退为屏幕 DPI（GetDeviceCaps）
UINT DpiSupportGetForWindow(HWND window);

#endif // DPI_SUPPORT_H
