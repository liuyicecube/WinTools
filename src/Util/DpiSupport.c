#include "DpiSupport.h"
#include <string.h>

typedef BOOL (WINAPI *SetProcessDpiAwarenessContextFunction)(HANDLE);
typedef BOOL (WINAPI *SetProcessDPIAwareFunction)(void);
typedef UINT (WINAPI *GetDpiForWindowFunction)(HWND);

// Windows 10 1703 之前的 user32.dll 不导出该函数，运行时动态获取，
// 避免在 Windows 7 上因缺少导入函数而无法启动。
// 使用 memcpy 把 FARPROC 转存到目标函数指针变量，避免非标准指针强制转换。
static BOOL LoadUser32Function(const char* name, void* target, size_t targetSize)
{
    if (target == NULL || targetSize != sizeof(FARPROC)) {
        return FALSE;
    }
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32 == NULL) {
        return FALSE;
    }
    FARPROC proc = GetProcAddress(user32, name);
    if (proc == NULL) {
        return FALSE;
    }
    memcpy(target, &proc, targetSize);
    return TRUE;
}

void DpiSupportEnable(void)
{
    // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4，Windows 10 1703+
    SetProcessDpiAwarenessContextFunction setContext = NULL;
    if (LoadUser32Function("SetProcessDpiAwarenessContext", &setContext, sizeof(setContext))) {
        if (setContext((HANDLE)(INT_PTR)-4)) {
            return;
        }
        // Windows 10 1607 可能不支持 V2，继续回退
    }

    // Windows Vista / 7 / 8 / 8.1 / 10：系统 DPI 感知
    SetProcessDPIAwareFunction setAware = NULL;
    if (LoadUser32Function("SetProcessDPIAware", &setAware, sizeof(setAware))) {
        setAware();
    }
}

UINT DpiSupportGetForWindow(HWND window)
{
    static GetDpiForWindowFunction getDpiForWindow = NULL;
    static BOOL resolved = FALSE;

    if (!resolved) {
        resolved = TRUE;
        LoadUser32Function("GetDpiForWindow", &getDpiForWindow, sizeof(getDpiForWindow));
    }
    if (getDpiForWindow != NULL && window != NULL) {
        UINT dpi = getDpiForWindow(window);
        if (dpi > 0) {
            return dpi;
        }
    }

    // Windows 7 回退：使用屏幕 DC 的系统 DPI
    UINT dpi = 96;
    HDC screenDc = GetDC(NULL);
    if (screenDc != NULL) {
        int pixels = GetDeviceCaps(screenDc, LOGPIXELSX);
        if (pixels > 0) {
            dpi = (UINT)pixels;
        }
        ReleaseDC(NULL, screenDc);
    }
    return dpi;
}
