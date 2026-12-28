#include <windows.h>
#include <shellapi.h>
#include <commdlg.h>
#include <objbase.h>
#include <shlobj.h>
#include <strsafe.h>
#include <stdlib.h>
#include <math.h>
#include <wchar.h>
#include "MainWindow.h"
#include "AppPath.h"
#include "ConfigStore.h"
#include "DpiSupport.h"
#include "Logger.h"
#include "MenuStore.h"
#include "ShortcutResolver.h"
#include "MenuItemDialog.h"
#include "ThemePalette.h"
#include "SettingsWindow.h"
#include "TextRenderer.h"

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0
#endif

// ---------------------------------------------------------------------------
// 常量定义
// ---------------------------------------------------------------------------

enum {
    BaseDpi = 96,
    BaseTitleBarHeight = 44,
    BasePadding = 16,
    BaseTitleFontSize = 18,
    BaseCategoryFontSize = 15,
    BaseBodyFontSize = 14,
    BaseCommandFontSize = 13,
    BaseMenuPadding = 12,
    BaseMenuRowHeight = 52,           // 一级菜单（分类）行高
    BaseShortcutTileWidth = 80,       // 二级图标网格的最小列宽
    BaseShortcutTileHeight = 94,      // 二级图标网格单元高度
    BaseShortcutTileGap = 6,          // 单元格之间的水平间距
    BaseShortcutIconSize = 40,        // 图标显示尺寸
    BaseShortcutDeleteSize = 22,      // 图标右上角删除按钮尺寸
    BaseShortcutNameChars = 6,        // 图标下方名称最多显示的字数
    BaseMenuRowGap = 8,
    BaseChildIndent = 14,             // 子项缩进
    BaseMenuIconInset = 8,
    BaseMenuChevronWidth = 22,
    BaseScrollbarWidth = 8,
    BaseScrollbarGap = 4,
    BaseTitleAddButtonWidth = 84,
    BaseTitleAddButtonHeight = 30,
    BaseEdgeTriggerSize = 2,          // 屏幕边缘触发区的半宽（逻辑像素）
    EdgeMonitorIntervalMs = 80,       // 隐藏状态下检测鼠标是否触边的间隔
    AnimationTimerIntervalMs = 12,
    DragAutoScrollMargin = 28,        // 拖动排序时靠近列表上下边缘自动滚动的感应区
    DragAutoScrollStep = 20,          // 每次自动滚动的距离
    DragScrollIntervalMs = 30,
    DragRepaintIntervalMs = 15,       // 拖动时重绘节流间隔（约 60 帧/秒）
    BaseDragIndicatorPen = 2,
    MaxVisibleMenuRows = 128,
    // 图标缓存需能容纳菜单中全部条目，避免滚动/拖动时反复淘汰重载
    MenuIconCacheSize = MaxMenuCategories * MaxMenuShortcuts,
    CategoryIconCacheSize = MaxMenuCategories
};

enum {
    TimerIdAnimation = 1,
    TimerIdHideDelay = 2,
    TimerIdExpandAnimation = 3,
    TimerIdEdgeMonitor = 4,
    TimerIdLaunchStatus = 5,
    TimerIdTooltip = 6,
    TimerIdDragScroll = 7,
    TimerIdDragRepaint = 8,
    TrayCallbackMessage = WM_APP + 1,
    LaunchResultMessage = WM_APP + 2,
    ActivateInstanceMessage = WM_APP + 3,  // 重复启动时由新实例通知旧实例呼出窗体
    IconLoadedMessage = WM_APP + 4,        // 后台线程完成图标提取后通知界面线程
    TrayIconId = 1,
    MenuCommandDockLeft = 1001,
    MenuCommandDockRight = 1002,
    MenuCommandDockTop = 1003,
    MenuCommandDockBottom = 1004,
    MenuCommandToggleAutoHide = 1005,
    MenuCommandExit = 1006,
    MenuCommandSettings = 1007,
    MenuCommandSetCategoryIcon = 1008,
    MenuCommandClearCategoryIcon = 1009
};

enum {
    HoverNone = 0,
    HoverAddButton = 1,
    HoverMenuItem = 2,
    HoverDeleteButton = 3,
    HoverAddShortcut = 4,
    HoverScrollThumb = 5,
    HoverScrollTrack = 6,
    HoverPinButton = 7
};

enum {
    MenuRowCategory = 0,
    MenuRowShortcut = 1,
    MenuRowAddShortcut = 2
};


static const wchar_t MainWindowClassName[] = L"LiuyToolsDockWindow";

// ---------------------------------------------------------------------------
// 窗体状态
// ---------------------------------------------------------------------------

typedef struct CategoryViewState {
    BOOL Expanded;
    double ExpandProgress;    // 0 = 折叠，1 = 完全展开
    double ExpandFrom;
    ULONGLONG ExpandStartTick;
    ULONG ExpandDurationMs;
    BOOL ExpandAnimating;
} CategoryViewState;

typedef struct MenuRowLayout {
    int Kind;                 // MenuRowCategory / MenuRowShortcut / MenuRowAddShortcut
    int CategoryIndex;
    int ShortcutIndex;        // 分类行为 -1
    RECT Rect;                // 行矩形（客户区坐标）
    RECT ClipRect;            // 可见区域（折叠动画时子项被裁剪）
    RECT DeleteRect;
    RECT ChevronRect;
} MenuRowLayout;

typedef struct MenuLayout {
    RECT AddButtonRect;
    RECT ListRect;
    RECT ScrollTrackRect;
    RECT ScrollThumbRect;
    MenuRowLayout Rows[MaxVisibleMenuRows];
    int RowCount;
    int MaxScroll;
    int PageScroll;
} MenuLayout;

typedef struct ShortcutIconCacheEntry {
    wchar_t Command[MenuPathCapacity];
    HICON Icon;
    ULONGLONG LastUseTick;
    UINT Hash;          // Command 的哈希，绘制时先比较哈希再比较字符串
    int Size;           // 提取图标时的像素尺寸（随 DPI 变化，尺寸不符时重新加载）
    BOOL Ready;         // FALSE = 已请求，后台线程正在提取图标
} ShortcutIconCacheEntry;

// 为图标缓存分配槽位：缓存满时淘汰最久未使用的项
static ShortcutIconCacheEntry* AllocateIconCacheEntry(ShortcutIconCacheEntry* cache, int* count, int capacity, ULONGLONG now)
{
    if (*count < capacity) {
        ShortcutIconCacheEntry* entry = &cache[(*count)++];
        entry->LastUseTick = now;
        entry->Hash = 0;
        entry->Ready = FALSE;
        return entry;
    }
    int oldest = 0;
    for (int index = 1; index < capacity; index++) {
        if (cache[index].LastUseTick < cache[oldest].LastUseTick) {
            oldest = index;
        }
    }
    if (cache[oldest].Icon != NULL) {
        DestroyIcon(cache[oldest].Icon);
        cache[oldest].Icon = NULL;
    }
    cache[oldest].Command[0] = L'\0';
    cache[oldest].LastUseTick = now;
    cache[oldest].Hash = 0;
    cache[oldest].Ready = FALSE;
    return &cache[oldest];
}

// ---------------------------------------------------------------------------
// 后台图标加载器
// Shell 图标提取（SHGetFileInfoW / LoadImageW）可能很慢甚至阻塞（如 .lnk 指向
// 网络位置或慢速磁盘）。此前在 WM_PAINT 中同步调用，导致启动读取菜单和拖动排序
// 重绘时界面卡死；现在统一交给后台线程提取，完成后通过 IconLoadedMessage 回填缓存。
// ---------------------------------------------------------------------------

enum {
    IconLoadShortcut = 0,
    IconLoadCategory = 1,
    IconLoaderWorkerCount = 4  // 多个工作线程：个别图标提取卡住时不阻塞其余图标
};

typedef struct IconLoadRequest {
    struct IconLoadRequest* Next;
    int Kind;
    int Size;           // 目标像素尺寸（按当前 DPI 缩放后的显示尺寸），直接按该尺寸提取高清图标
    wchar_t Key[MenuPathCapacity];
} IconLoadRequest;

typedef struct IconLoadResult {
    int Kind;
    int Size;
    HICON Icon;
    wchar_t Key[MenuPathCapacity];
} IconLoadResult;

static CRITICAL_SECTION IconLoaderLock;
static BOOL IconLoaderLockReady;
static BOOL IconLoaderStarted;
static HANDLE IconLoaderWakeEvent;
static HANDLE IconLoaderStopEvent;
static HWND IconLoaderWindow;
static IconLoadRequest* IconLoaderHead;
static IconLoadRequest* IconLoaderTail;
static BOOL IconLoaderStopping;

static UINT HashIconKey(const wchar_t* key)
{
    UINT hash = 2166136261u; // FNV-1a
    if (key != NULL) {
        for (const wchar_t* character = key; *character != L'\0'; character++) {
            hash ^= (UINT)*character;
            hash *= 16777619u;
        }
    }
    return hash;
}

// 取路径中文件名部分的扩展名（含 '.'），没有则返回 NULL
static const wchar_t* GetPathExtension(const wchar_t* path)
{
    if (path == NULL) {
        return NULL;
    }
    const wchar_t* lastDot = NULL;
    for (const wchar_t* character = path; *character != L'\0'; character++) {
        if (*character == L'\\' || *character == L'/') {
            lastDot = NULL;
        } else if (*character == L'.') {
            lastDot = character;
        }
    }
    return lastDot;
}

// 规范化命令路径：展开环境变量、去掉首尾空白与引号；不带引号且带参数时截取可执行文件部分
static void NormalizeCommandPath(const wchar_t* command, wchar_t* output, int capacity)
{
    if (output == NULL || capacity <= 0) {
        return;
    }
    output[0] = L'\0';
    if (command == NULL) {
        return;
    }
    const wchar_t* start = command;
    while (*start == L' ' || *start == L'\t') {
        start++;
    }
    wchar_t expanded[MenuPathCapacity];
    DWORD expandedLength = ExpandEnvironmentStringsW(start, expanded, ARRAYSIZE(expanded));
    const wchar_t* text = (expandedLength > 0 && expandedLength <= ARRAYSIZE(expanded)) ? expanded : start;
    while (*text == L' ' || *text == L'\t') {
        text++;
    }

    if (text[0] == L'"') {
        text++;
        int length = 0;
        while (*text != L'\0' && *text != L'"' && length < capacity - 1) {
            output[length++] = *text++;
        }
        output[length] = L'\0';
        return;
    }

    int length = lstrlenW(text);
    while (length > 0 && (text[length - 1] == L' ' || text[length - 1] == L'\t')) {
        length--;
    }
    if (length > capacity - 1) {
        length = capacity - 1;
    }
    memcpy(output, text, (size_t)length * sizeof(wchar_t));
    output[length] = L'\0';

    if (GetFileAttributesW(output) == INVALID_FILE_ATTRIBUTES) {
        // 形如 C:\App\app.exe -tray：从后向前在空白处尝试截取存在的路径（限制尝试次数）
        int attempts = 0;
        for (int cut = length - 1; cut > 0 && attempts < 8; cut--) {
            if (output[cut] != L' ' && output[cut] != L'\t') {
                continue;
            }
            attempts++;
            wchar_t candidate[MenuPathCapacity];
            memcpy(candidate, output, (size_t)cut * sizeof(wchar_t));
            candidate[cut] = L'\0';
            if (GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES) {
                StringCchCopyW(output, capacity, candidate);
                return;
            }
        }
    }
}

static HICON LoadStockIcon(SHSTOCKICONID id)
{
    SHSTOCKICONINFO info;
    ZeroMemory(&info, sizeof(info));
    info.cbSize = sizeof(info);
    if (SUCCEEDED(SHGetStockIconInfo(id, SHGSI_ICON | SHGSI_LARGEICON, &info)) && info.hIcon != NULL) {
        return info.hIcon;
    }
    return NULL;
}

// 按目标显示像素尺寸提取程序图标：优先用 PrivateExtractIconsW 直接取对应尺寸的图标资源，
// 避免 ExtractIconExW 只能拿 32x32 再放大导致的模糊。
static HICON LoadExecutableIcon(const wchar_t* path, int iconIndex, int size)
{
    if (size < 16) {
        size = 16;
    }
    HICON icon = NULL;
    if (PrivateExtractIconsW(path, iconIndex, size, size, &icon, NULL, 1, 0) > 0 && icon != NULL) {
        return icon;
    }
    HICON largeIcon = NULL;
    UINT extracted = ExtractIconExW(path, iconIndex, &largeIcon, NULL, 1);
    if (extracted > 0 && largeIcon != NULL) {
        return largeIcon;
    }
    return NULL;
}

static HICON LoadPathIconBlocking(const wchar_t* path, int depth, int size);

// 解析 .lnk 的图标位置 / 目标并直接提取图标，不调用可能卡死的 Shell 图标服务
static HICON LoadShortcutFileIcon(const wchar_t* lnkPath, int depth, int size)
{
    IShellLinkW* shellLink = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void**)&shellLink)) ||
        shellLink == NULL) {
        return NULL;
    }
    HICON icon = NULL;
    IPersistFile* persistFile = NULL;
    if (SUCCEEDED(shellLink->lpVtbl->QueryInterface(shellLink, &IID_IPersistFile, (void**)&persistFile)) &&
        persistFile != NULL) {
        if (SUCCEEDED(persistFile->lpVtbl->Load(persistFile, lnkPath, STGM_READ))) {
            wchar_t iconLocation[MAX_PATH * 2];
            int iconIndex = 0;
            if (SUCCEEDED(shellLink->lpVtbl->GetIconLocation(shellLink, iconLocation, ARRAYSIZE(iconLocation), &iconIndex)) &&
                iconLocation[0] != L'\0') {
                wchar_t expanded[MAX_PATH * 2];
                DWORD expandedLength = ExpandEnvironmentStringsW(iconLocation, expanded, ARRAYSIZE(expanded));
                const wchar_t* location = (expandedLength > 0 && expandedLength <= ARRAYSIZE(expanded)) ? expanded : iconLocation;
                const wchar_t* locationExtension = GetPathExtension(location);
                if (locationExtension != NULL && lstrcmpiW(locationExtension, L".ico") == 0) {
                    icon = (HICON)LoadImageW(NULL, location, IMAGE_ICON, size, size, LR_LOADFROMFILE);
                }
                if (icon == NULL) {
                    icon = LoadExecutableIcon(location, iconIndex, size);
                }
                if (icon == NULL && iconIndex != 0) {
                    icon = LoadExecutableIcon(location, 0, size);
                }
            }
            if (icon == NULL && depth < 3) {
                wchar_t target[MAX_PATH * 2];
                if (SUCCEEDED(shellLink->lpVtbl->GetPath(shellLink, target, ARRAYSIZE(target), NULL, 0)) && target[0] != L'\0') {
                    icon = LoadPathIconBlocking(target, depth + 1, size);
                }
            }
        }
        persistFile->lpVtbl->Release(persistFile);
    }
    shellLink->lpVtbl->Release(shellLink);
    return icon;
}

// 直接从文件资源提取图标（.exe/.dll/.cpl/.scr/.ico/.lnk）；其余类型只按扩展名取系统默认图标
static HICON LoadPathIconBlocking(const wchar_t* path, int depth, int size)
{
    if (path == NULL || path[0] == L'\0' || depth > 3) {
        return NULL;
    }
    // UNC 路径不访问文件属性（不可达共享会阻塞很久），直接按扩展名取默认图标
    BOOL isUncPath = path[0] == L'\\' && path[1] == L'\\';
    DWORD attributes = isUncPath ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(path);
    if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        HICON folderIcon = LoadStockIcon(SIID_FOLDER);
        if (folderIcon != NULL) {
            return folderIcon;
        }
    }

    const wchar_t* extension = GetPathExtension(path);
    if (extension != NULL && attributes != INVALID_FILE_ATTRIBUTES) {
        if (lstrcmpiW(extension, L".ico") == 0) {
            HICON icon = (HICON)LoadImageW(NULL, path, IMAGE_ICON, size, size, LR_LOADFROMFILE);
            if (icon != NULL) {
                return icon;
            }
        } else if (lstrcmpiW(extension, L".lnk") == 0) {
            HICON icon = LoadShortcutFileIcon(path, depth, size);
            if (icon != NULL) {
                return icon;
            }
        } else if (lstrcmpiW(extension, L".exe") == 0 || lstrcmpiW(extension, L".dll") == 0 ||
                   lstrcmpiW(extension, L".cpl") == 0 || lstrcmpiW(extension, L".scr") == 0 ||
                   lstrcmpiW(extension, L".ocx") == 0) {
            HICON icon = LoadExecutableIcon(path, 0, size);
            if (icon != NULL) {
                return icon;
            }
        }
    }

    // 通用默认图标：按扩展名取系统图标。注意：即使带 SHGFI_USEFILEATTRIBUTES，
    // 传入 UNC 路径仍会触发网络访问而阻塞，因此 UNC 路径改用仅含扩展名的本地占位名查询。
    wchar_t syntheticPath[MAX_PATH];
    const wchar_t* shellQueryPath = path;
    if (isUncPath) {
        StringCchCopyW(syntheticPath, ARRAYSIZE(syntheticPath), L"file");
        if (extension != NULL) {
            StringCchCatW(syntheticPath, ARRAYSIZE(syntheticPath), extension);
        }
        shellQueryPath = syntheticPath;
    }
    SHFILEINFOW fileInfo;
    ZeroMemory(&fileInfo, sizeof(fileInfo));
    DWORD fileAttribute = (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
        ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    if (SHGetFileInfoW(shellQueryPath, fileAttribute, &fileInfo, sizeof(fileInfo),
            SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES) != 0 && fileInfo.hIcon != NULL) {
        return fileInfo.hIcon;
    }
    if (extension != NULL && (lstrcmpiW(extension, L".exe") == 0 || lstrcmpiW(extension, L".lnk") == 0)) {
        return LoadStockIcon(SIID_APPLICATION);
    }
    return LoadStockIcon(SIID_DOCNOASSOC);
}

static HICON LoadShortcutIconBlocking(const wchar_t* command, int size)
{
    if (command == NULL || command[0] == L'\0' || wcsstr(command, L"://") != NULL) {
        return NULL;
    }
    wchar_t target[MenuPathCapacity];
    NormalizeCommandPath(command, target, ARRAYSIZE(target));
    if (target[0] == L'\0') {
        return NULL;
    }
    BOOL hasPathPart = wcschr(target, L'\\') != NULL || wcschr(target, L'/') != NULL || wcschr(target, L':') != NULL;
    if (!hasPathPart) {
        wchar_t resolvedPath[MAX_PATH];
        DWORD found = SearchPathW(NULL, target, NULL, ARRAYSIZE(resolvedPath), resolvedPath, NULL);
        if (found <= 0 || found >= ARRAYSIZE(resolvedPath)) {
            return NULL;
        }
        StringCchCopyW(target, ARRAYSIZE(target), resolvedPath);
    }
    return LoadPathIconBlocking(target, 0, size);
}

static HICON LoadCategoryIconBlocking(const wchar_t* iconPath, int size)
{
    if (iconPath == NULL || iconPath[0] == L'\0') {
        return NULL;
    }
    wchar_t path[MenuPathCapacity];
    NormalizeCommandPath(iconPath, path, ARRAYSIZE(path));
    if (path[0] == L'\0') {
        return NULL;
    }
    if (path[0] == L'\\' && path[1] == L'\\') {
        return LoadPathIconBlocking(path, 0, size);
    }
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) {
        return NULL; // 图标文件不存在：回退为首字图标
    }
    return LoadPathIconBlocking(path, 0, size);
}

static DWORD WINAPI IconLoaderThreadProc(LPVOID parameter)
{
    (void)parameter;
    BOOL comInitialized = SUCCEEDED(CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    for (;;) {
        HANDLE waits[2] = { IconLoaderStopEvent, IconLoaderWakeEvent };
        DWORD wait = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (wait != WAIT_OBJECT_0 + 1) {
            break; // 收到停止事件（或等待失败）
        }

        EnterCriticalSection(&IconLoaderLock);
        IconLoadRequest* request = IconLoaderHead;
        if (request != NULL) {
            IconLoaderHead = request->Next;
            if (IconLoaderHead == NULL) {
                IconLoaderTail = NULL;
            } else {
                SetEvent(IconLoaderWakeEvent); // 队列还有任务：唤醒其它工作线程并行处理
            }
        }
        BOOL stopping = IconLoaderStopping;
        LeaveCriticalSection(&IconLoaderLock);
        if (request == NULL) {
            continue;
        }
        if (stopping) {
            HeapFree(GetProcessHeap(), 0, request);
            break;
        }

        HICON icon = request->Kind == IconLoadShortcut
            ? LoadShortcutIconBlocking(request->Key, request->Size)
            : LoadCategoryIconBlocking(request->Key, request->Size);
        int kind = request->Kind;
        int size = request->Size;
        wchar_t key[MenuPathCapacity];
        StringCchCopyW(key, ARRAYSIZE(key), request->Key);
        HeapFree(GetProcessHeap(), 0, request);

        IconLoadResult* result = (IconLoadResult*)HeapAlloc(GetProcessHeap(), 0, sizeof(*result));
        BOOL delivered = FALSE;
        if (result != NULL) {
            result->Kind = kind;
            result->Size = size;
            result->Icon = icon;
            StringCchCopyW(result->Key, ARRAYSIZE(result->Key), key);
            EnterCriticalSection(&IconLoaderLock);
            if (IconLoaderWindow != NULL && !IconLoaderStopping) {
                delivered = PostMessageW(IconLoaderWindow, IconLoadedMessage, 0, (LPARAM)result);
            }
            LeaveCriticalSection(&IconLoaderLock);
            if (!delivered) {
                HeapFree(GetProcessHeap(), 0, result);
                result = NULL;
            }
        }
        if (!delivered && icon != NULL) {
            DestroyIcon(icon);
        }
    }
    if (comInitialized) {
        CoUninitialize();
    }
    return 0;
}

static void IconLoaderEnsureStarted(HWND window)
{
    if (!IconLoaderLockReady) {
        InitializeCriticalSection(&IconLoaderLock);
        IconLoaderLockReady = TRUE;
    }
    EnterCriticalSection(&IconLoaderLock);
    IconLoaderStopping = FALSE;
    IconLoaderWindow = window;
    LeaveCriticalSection(&IconLoaderLock);
    if (IconLoaderStopEvent == NULL) {
        IconLoaderStopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    }
    if (IconLoaderWakeEvent == NULL) {
        IconLoaderWakeEvent = CreateEventW(NULL, FALSE, FALSE, NULL);
    }
    if (!IconLoaderStarted && IconLoaderStopEvent != NULL && IconLoaderWakeEvent != NULL) {
        for (int index = 0; index < IconLoaderWorkerCount; index++) {
            HANDLE worker = CreateThread(NULL, 0, IconLoaderThreadProc, NULL, 0, NULL);
            if (worker != NULL) {
                CloseHandle(worker); // 不等待线程结束，句柄无需保留
                IconLoaderStarted = TRUE;
            }
        }
    }
}

static void IconLoaderShutdown(void)
{
    if (!IconLoaderLockReady) {
        return;
    }
    EnterCriticalSection(&IconLoaderLock);
    IconLoaderStopping = TRUE;
    IconLoaderWindow = NULL;
    IconLoadRequest* pending = IconLoaderHead;
    IconLoaderHead = NULL;
    IconLoaderTail = NULL;
    LeaveCriticalSection(&IconLoaderLock);
    while (pending != NULL) {
        IconLoadRequest* next = pending->Next;
        HeapFree(GetProcessHeap(), 0, pending);
        pending = next;
    }
    if (IconLoaderStopEvent != NULL) {
        SetEvent(IconLoaderStopEvent);
    }
}

static void RequestIconLoad(int kind, const wchar_t* key, int size)
{
    if (!IconLoaderLockReady || IconLoaderStopping || !IconLoaderStarted ||
        key == NULL || key[0] == L'\0') {
        return;
    }
    IconLoadRequest* request = (IconLoadRequest*)HeapAlloc(GetProcessHeap(), 0, sizeof(*request));
    if (request == NULL) {
        return;
    }
    request->Next = NULL;
    request->Kind = kind;
    request->Size = size;
    StringCchCopyW(request->Key, ARRAYSIZE(request->Key), key);
    EnterCriticalSection(&IconLoaderLock);
    if (IconLoaderTail != NULL) {
        IconLoaderTail->Next = request;
    } else {
        IconLoaderHead = request;
    }
    IconLoaderTail = request;
    LeaveCriticalSection(&IconLoaderLock);
    if (IconLoaderWakeEvent != NULL) {
        SetEvent(IconLoaderWakeEvent);
    }
}


// 后台线程启动快捷方式时的请求/结果数据
typedef struct LaunchRequest {
    HWND Window;
    int CategoryIndex;
    int ShortcutIndex;
    INT_PTR Result;
    wchar_t Name[MenuNameCapacity];
    wchar_t Command[MenuPathCapacity];
} LaunchRequest;

typedef struct WindowState {
    HINSTANCE Instance;
    HWND Window;
    HMONITOR DockMonitor;  // 停靠的目标显示器（隐藏后窗体在屏幕外，不能再依赖 MonitorFromWindow）
    AppConfig Config;
    ThemePalette Palette;
    MenuStore Menu;
    CategoryViewState CategoryViews[MaxMenuCategories];
    ShortcutIconCacheEntry IconCache[MenuIconCacheSize];
    int IconCacheCount;
    ShortcutIconCacheEntry CategoryIconCache[CategoryIconCacheSize];
    int CategoryIconCacheCount;
    int ContextCategoryIndex;
    HFONT TitleFont;
    HFONT CategoryFont;
    HFONT BodyFont;
    HFONT CommandFont;
    BOOL TextRendererReady;    // DirectWrite 文字渲染是否可用（不可用时回退 GDI）
    UINT Dpi;
    BOOL ShouldShow;       // 逻辑目标状态：TRUE = 完全展开，FALSE = 收起
    BOOL IsAnimating;
    BOOL AnimExpanding;
    BOOL IsDragging;
    BOOL MenuOpen;
    BOOL ModalDialogOpen;      // 模态对话框打开期间屏蔽托盘与全局菜单操作
    BOOL TrayAdded;
    BOOL TrackingMouse;
    RECT AnimFrom;
    RECT AnimTo;
    ULONGLONG AnimStartTick;
    ULONG AnimDuration;
    UINT TaskbarCreatedMessage;
    NOTIFYICONDATAW TrayData;

    int MenuScroll;
    int HoverKind;
    int HoverCategory;
    int HoverShortcut;

    // 快捷方式启动反馈（点击后立即提示"正在启动"，避免慢程序无响应感）
    BOOL LaunchFeedbackActive;
    int LaunchCategory;
    int LaunchShortcut;
    BOOL LaunchStatusFailed;
    wchar_t LaunchStatusText[160];

    // 标题栏按钮悬浮提示
    BOOL TooltipVisible;

    // 双击一级菜单名称重命名
    int LastCategoryClick;

    // 垂直滚动条拖动
    BOOL ScrollDragging;
    int ScrollDragStartY;
    int ScrollDragStartScroll;

    // 快捷方式拖动排序
    BOOL PointerDownActive;      // 左键已按在快捷方式/分类标题上，尚未超过拖动阈值
    BOOL PointerDownIsCategory;  // TRUE = 按下的是分类标题行（松开=展开/折叠，拖动=调整菜单顺序）
    int PointerCategory;
    int PointerShortcut;
    POINT PointerDownPoint;      // 按下时的客户区坐标
    RECT PointerDownTileRect;    // 按下时该图标的矩形（客户区坐标）
    BOOL ShortcutDragActive;     // 正在拖动快捷方式
    BOOL CategoryDragActive;     // 正在拖动一级菜单（分类）
    int CategoryDragIndex;       // 被拖动的分类原下标
    BOOL CategoryDragTargetValid;
    int CategoryDragInsertBefore; // 插入指示线所在的原分类下标（CategoryCount 表示末尾）
    int CategoryDragTargetIndex; // 移动完成后的最终下标
    int DragCategory;            // 源分类
    int DragShortcut;            // 源快捷方式下标
    POINT DragGrabOffset;        // 鼠标相对被拖动图标左上角的偏移
    SIZE DragTileSize;
    POINT DragCursor;            // 当前鼠标客户区坐标
    BOOL DragTargetValid;
    BOOL DragTargetOnHeader;     // 目标为其它分类的标题行（追加到该分类末尾）
    int DragTargetCategory;
    int DragTargetSlot;          // 插入指示所在的网格槽位（ShortcutCount 表示“＋ 添加”槽）
    int DragTargetIndex;         // 移动完成后的最终下标
    int DragScrollDirection;     // -1 向上、1 向下、0 不滚动
    BOOL DragScrollTimerActive;
    // 拖动幽灵：独立分层浮窗（逐像素透明 + 柔和阴影），跟随鼠标只移动浮窗，不重绘主窗体
    HWND DragGhostWindow;
    HDC DragGhostDc;
    HBITMAP DragGhostBitmap;
    HGDIOBJ DragGhostOldBitmap;
    SIZE DragGhostSize;
    int DragGhostPadding;

    // 持久化双缓冲：避免每帧重建兼容位图
    HDC BackBufferDc;
    HBITMAP BackBufferBitmap;
    HGDIOBJ BackBufferOldBitmap;
    int BackBufferWidth;
    int BackBufferHeight;

    // 未落盘的修改标记：退出时仅在确有未保存修改时才写文件
    BOOL WindowConfigDirty;
    BOOL MenuConfigDirty;
} WindowState;

static WindowState* MainWindowState;
// 移除菜单图标缓存中的指定路径（图标被修改/清除后调用，使其立即生效）
static void RemoveCategoryIconCacheEntry(WindowState* state, const wchar_t* iconPath)
{
    if (state == NULL || iconPath == NULL || iconPath[0] == L'\0') {
        return;
    }
    for (int index = 0; index < state->CategoryIconCacheCount; index++) {
        if (wcscmp(state->CategoryIconCache[index].Command, iconPath) == 0) {
            if (state->CategoryIconCache[index].Icon != NULL) {
                DestroyIcon(state->CategoryIconCache[index].Icon);
            }
            for (int current = index; current < state->CategoryIconCacheCount - 1; current++) {
                state->CategoryIconCache[current] = state->CategoryIconCache[current + 1];
            }
            state->CategoryIconCacheCount--;
            ZeroMemory(&state->CategoryIconCache[state->CategoryIconCacheCount], sizeof(ShortcutIconCacheEntry));
            index--;
        }
    }
}
static HHOOK MouseWheelHook;
static LRESULT CALLBACK MouseWheelHookProc(int code, WPARAM wParam, LPARAM lParam);

static LRESULT CALLBACK MainWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
static void ClampMenuScroll(WindowState* state);
static void ToggleAutoHide(WindowState* state);
static BOOL CreateDragGhost(WindowState* state);
static void MoveDragGhost(WindowState* state);
static void DestroyDragGhost(WindowState* state);
static BOOL UpdateHoverState(WindowState* state, POINT point);
static void LaunchShortcut(WindowState* state, int categoryIndex, int shortcutIndex);
static void BeginShortcutPointer(WindowState* state, int categoryIndex, int shortcutIndex, POINT point, const RECT* tileRect);
static void UpdateShortcutPointerMove(WindowState* state, POINT point);
static BOOL FinishShortcutPointerUp(WindowState* state);
static void CancelShortcutDrag(WindowState* state);
static void PaintShortcutDragOverlay(WindowState* state, HDC dc, int width, int height, const MenuLayout* layout);

// 快捷方式按下 / 拖动期间暂停悬停、滚轮与自动收起
static BOOL IsShortcutPointerBusy(const WindowState* state)
{
    return state != NULL && (state->PointerDownActive || state->ShortcutDragActive || state->CategoryDragActive);
}

// ---------------------------------------------------------------------------
// 基础辅助函数
// ---------------------------------------------------------------------------

static int ScaleValue(const WindowState* state, int logical)
{
    return MulDiv(logical, (int)state->Dpi, BaseDpi);
}

static double EaseOutCubic(double progress)
{
    double remaining = 1.0 - progress;
    return 1.0 - remaining * remaining * remaining;
}

static const wchar_t* GetEdgeDisplayName(DockEdge edge)
{
    switch (edge) {
    case DockEdgeLeft:
        return L"左侧边缘";
    case DockEdgeTop:
        return L"顶部边缘";
    case DockEdgeBottom:
        return L"底部边缘";
    case DockEdgeRight:
    default:
        return L"右侧边缘";
    }
}

static int GetScaledPanelSize(const WindowState* state)
{
    return ScaleValue(state, state->Config.PanelSize);
}

static RECT GetTitlePinButtonRect(const WindowState* state)
{
    RECT client;
    GetClientRect(state->Window, &client);
    int width = client.right - client.left;
    int titleHeight = ScaleValue(state, BaseTitleBarHeight);
    int buttonHeight = ScaleValue(state, BaseTitleAddButtonHeight);
    int marginRight = ScaleValue(state, 10);
    RECT rect;
    rect.right = width - marginRight;
    rect.left = rect.right - buttonHeight;
    rect.top = (titleHeight - buttonHeight) / 2;
    rect.bottom = rect.top + buttonHeight;
    return rect;
}

static RECT GetTitleAddButtonRect(const WindowState* state)
{
    RECT client;
    GetClientRect(state->Window, &client);
    int width = client.right - client.left;
    int titleHeight = ScaleValue(state, BaseTitleBarHeight);
    int buttonWidth = ScaleValue(state, BaseTitleAddButtonWidth);
    int buttonHeight = ScaleValue(state, BaseTitleAddButtonHeight);
    int pinGap = ScaleValue(state, 6);
    RECT pinRect = GetTitlePinButtonRect(state);
    RECT rect;
    rect.right = pinRect.left - pinGap;
    rect.left = rect.right - buttonWidth;
    rect.top = (titleHeight - buttonHeight) / 2;
    rect.bottom = rect.top + buttonHeight;
    (void)width;
    return rect;
}

static HMONITOR GetTargetMonitor(const WindowState* state)
{
    if (state->DockMonitor != NULL) {
        return state->DockMonitor;
    }
    if (state->Window != NULL) {
        return MonitorFromWindow(state->Window, MONITOR_DEFAULTTONEAREST);
    }
    POINT origin = { 0, 0 };
    return MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
}

static RECT GetTargetWorkArea(const WindowState* state)
{
    RECT workArea = { 0 };
    HMONITOR monitor = GetTargetMonitor(state);
    MONITORINFO info = { 0 };
    info.cbSize = sizeof(info);
    if (monitor != NULL && GetMonitorInfoW(monitor, &info)) {
        workArea = info.rcWork;
    }
    return workArea;
}

static RECT GetTargetMonitorRect(const WindowState* state)
{
    RECT monitorRect = { 0 };
    HMONITOR monitor = GetTargetMonitor(state);
    MONITORINFO info = { 0 };
    info.cbSize = sizeof(info);
    if (monitor != NULL && GetMonitorInfoW(monitor, &info)) {
        monitorRect = info.rcMonitor;
    }
    return monitorRect;
}

// 计算窗体在屏幕上的目标矩形：
//   expanded = TRUE  停靠在工作区边缘完全展开
//   expanded = FALSE 完全移出显示器外（不留任何可见边）
static RECT ComputePanelRect(const WindowState* state, BOOL expanded)
{
    RECT work = GetTargetWorkArea(state);
    RECT monitor = GetTargetMonitorRect(state);
    int thickness = GetScaledPanelSize(state);
    RECT rect = { 0, 0, 0, 0 };

    if (expanded) {
        switch (state->Config.Edge) {
        case DockEdgeLeft:
            rect.left = work.left;
            rect.top = work.top;
            rect.right = rect.left + thickness;
            rect.bottom = work.bottom;
            break;
        case DockEdgeTop:
            rect.left = work.left;
            rect.top = work.top;
            rect.right = work.right;
            rect.bottom = rect.top + thickness;
            break;
        case DockEdgeBottom:
            rect.left = work.left;
            rect.top = work.bottom - thickness;
            rect.right = work.right;
            rect.bottom = work.bottom;
            break;
        case DockEdgeRight:
        default:
            rect.left = work.right - thickness;
            rect.top = work.top;
            rect.right = work.right;
            rect.bottom = work.bottom;
            break;
        }
        return rect;
    }

    // 收起状态：整个窗体移到显示器外
    switch (state->Config.Edge) {
    case DockEdgeLeft:
        rect.left = monitor.left - thickness;
        rect.top = work.top;
        rect.right = monitor.left;
        rect.bottom = work.bottom;
        break;
    case DockEdgeTop:
        rect.left = work.left;
        rect.top = monitor.top - thickness;
        rect.right = work.right;
        rect.bottom = monitor.top;
        break;
    case DockEdgeBottom:
        rect.left = work.left;
        rect.top = monitor.bottom;
        rect.right = work.right;
        rect.bottom = monitor.bottom + thickness;
        break;
    case DockEdgeRight:
    default:
        rect.left = monitor.right;
        rect.top = work.top;
        rect.right = monitor.right + thickness;
        rect.bottom = work.bottom;
        break;
    }
    return rect;
}

static void SetWindowRect(HWND window, const RECT* rect)
{
    SetWindowPos(window, NULL, rect->left, rect->top, rect->right - rect->left, rect->bottom - rect->top,
        SWP_NOZORDER | SWP_NOACTIVATE);
}

static BOOL IsCursorInsideWindow(HWND window)
{
    POINT cursor;
    if (!GetCursorPos(&cursor)) {
        return FALSE;
    }
    RECT rect;
    if (!GetWindowRect(window, &rect)) {
        return FALSE;
    }
    return PtInRect(&rect, cursor);
}

static void SaveWindowConfig(WindowState* state)
{
    state->WindowConfigDirty = TRUE; // 写入成功前保持脏标记，退出阶段可重试
    wchar_t path[MAX_PATH];
    if (!AppPathGetConfigFile(path, ARRAYSIZE(path))) {
        return;
    }
    if (ConfigSave(&state->Config, path)) {
        state->WindowConfigDirty = FALSE;
        LoggerInfo(L"配置已保存：%ls", path);
    } else {
        LoggerError(L"配置保存失败：%ls", path);
    }
}

static void SaveMenuConfig(WindowState* state)
{
    state->MenuConfigDirty = TRUE; // 写入成功前保持脏标记，退出阶段可重试
    wchar_t path[MAX_PATH];
    if (!AppPathGetMenuFile(path, ARRAYSIZE(path))) {
        return;
    }
    if (MenuStoreSave(&state->Menu, path)) {
        state->MenuConfigDirty = FALSE;
        LoggerInfo(L"抽屉菜单已保存：%ls（菜单 %d 个）", path, state->Menu.CategoryCount);
    } else {
        LoggerError(L"抽屉菜单保存失败：%ls", path);
    }
}

static int CALLBACK FontFamilyEnumProc(const LOGFONTW* font, const TEXTMETRICW* metrics, DWORD type, LPARAM param)
{
    (void)font;
    (void)metrics;
    (void)type;
    *(BOOL*)param = TRUE;
    return 0; // 找到目标字体即停止枚举
}

static BOOL IsFontFamilyAvailable(const wchar_t* faceName)
{
    HDC dc = GetDC(NULL);
    if (dc == NULL) {
        return FALSE;
    }
    LOGFONTW filter;
    ZeroMemory(&filter, sizeof(filter));
    filter.lfCharSet = DEFAULT_CHARSET;
    StringCchCopyW(filter.lfFaceName, ARRAYSIZE(filter.lfFaceName), faceName);
    BOOL found = FALSE;
    EnumFontFamiliesExW(dc, &filter, FontFamilyEnumProc, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

// 选择界面字体：优先 Microsoft YaHei UI（Win8+ 内置，字形与行距更适合小字号界面），
// 其次 Microsoft YaHei，缺失时退回 Segoe UI / 系统默认字体，保证任何机器都有合适回退。
static const wchar_t* GetUiFontName(void)
{
    static const wchar_t* cachedName = NULL;
    if (cachedName == NULL) {
        if (IsFontFamilyAvailable(L"Microsoft YaHei UI")) {
            cachedName = L"Microsoft YaHei UI";
        } else if (IsFontFamilyAvailable(L"Microsoft YaHei")) {
            cachedName = L"Microsoft YaHei";
        } else {
            cachedName = L"Segoe UI";
        }
    }
    return cachedName;
}

static void CreateWindowFonts(WindowState* state)
{
    // DPI 变化时重建字体：先释放旧字体，避免句柄泄漏
    if (state->TitleFont != NULL) {
        DeleteObject(state->TitleFont);
        state->TitleFont = NULL;
    }
    if (state->CategoryFont != NULL) {
        DeleteObject(state->CategoryFont);
        state->CategoryFont = NULL;
    }
    if (state->BodyFont != NULL) {
        DeleteObject(state->BodyFont);
        state->BodyFont = NULL;
    }
    if (state->CommandFont != NULL) {
        DeleteObject(state->CommandFont);
        state->CommandFont = NULL;
    }
    const wchar_t* fontName = GetUiFontName();
    // 以下 GDI 字体仅在 DirectWrite 不可用时作为回退使用
    state->TitleFont = CreateFontW(-ScaleValue(state, BaseTitleFontSize), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, fontName);
    state->CategoryFont = CreateFontW(-ScaleValue(state, BaseCategoryFontSize), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, fontName);
    state->BodyFont = CreateFontW(-ScaleValue(state, BaseBodyFontSize), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, fontName);
    state->CommandFont = CreateFontW(-ScaleValue(state, BaseCommandFontSize), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, fontName);
    if (state->TitleFont == NULL) {
        state->TitleFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }
    if (state->CategoryFont == NULL) {
        state->CategoryFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }
    if (state->BodyFont == NULL) {
        state->BodyFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }
    if (state->CommandFont == NULL) {
        state->CommandFont = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    }
}

static COLORREF MixColor(COLORREF from, COLORREF to, double ratio)
{
    return ThemeMixColor(from, to, ratio);
}

// 根据配置中的界面风格 / 强调色计算调色板
static void UpdateThemePalette(WindowState* state)
{
    ThemePaletteBuild(&state->Config, &state->Palette);
}

static void FillColorRect(HDC dc, int left, int top, int right, int bottom, COLORREF color)
{
    if (right <= left || bottom <= top) {
        return;
    }
    RECT rect = { left, top, right, bottom };
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rect, brush);
    DeleteObject(brush);
}

// 垂直渐变（分段填充，避免逐像素绘制）
static void PaintVerticalGradient(HDC dc, int left, int top, int right, int bottom, COLORREF topColor, COLORREF bottomColor)
{
    if (right <= left || bottom <= top) {
        return;
    }
    if (topColor == bottomColor) {
        FillColorRect(dc, left, top, right, bottom, topColor);
        return;
    }
    int height = bottom - top;
    int bands = height < 96 ? height : 96;
    if (bands < 1) {
        bands = 1;
    }
    for (int index = 0; index < bands; index++) {
        int bandTop = top + height * index / bands;
        int bandBottom = top + height * (index + 1) / bands;
        double ratio = (double)(index + 0.5) / (double)bands;
        FillColorRect(dc, left, bandTop, right, bandBottom, MixColor(topColor, bottomColor, ratio));
    }
}

// ---------------------------------------------------------------------------
// 鼠标跟踪与自动收起
// ---------------------------------------------------------------------------

static void StartTrackingMouse(WindowState* state)
{
    if (state->TrackingMouse || state->Window == NULL) {
        return;
    }
    TRACKMOUSEEVENT track = { 0 };
    track.cbSize = sizeof(track);
    track.dwFlags = TME_LEAVE;
    track.hwndTrack = state->Window;
    if (TrackMouseEvent(&track)) {
        state->TrackingMouse = TRUE;
    }
}

static void ScheduleHideIfNeeded(WindowState* state)
{
    if (!state->ShouldShow || !state->Config.AutoHide || state->IsDragging || state->MenuOpen ||
        IsShortcutPointerBusy(state)) {
        return;
    }
    if (IsCursorInsideWindow(state->Window)) {
        StartTrackingMouse(state);
        return;
    }
    UINT delay = state->Config.HideDelayMs > 0 ? (UINT)state->Config.HideDelayMs : 1;
    SetTimer(state->Window, TimerIdHideDelay, delay, NULL);
}

// ---------------------------------------------------------------------------
// 窗体滑入 / 滑出与动画（主窗口本身就是从屏幕边缘滑出的抽屉）
// ---------------------------------------------------------------------------

static int InterpolateValue(int from, int to, double eased)
{
    double value = (double)from + ((double)to - (double)from) * eased;
    return (int)(value >= 0 ? value + 0.5 : value - 0.5);
}

static void OnAnimationTimer(WindowState* state)
{
    if (!state->IsAnimating || state->Window == NULL) {
        if (state->Window != NULL) {
            KillTimer(state->Window, TimerIdAnimation);
        }
        state->IsAnimating = FALSE;
        return;
    }

    ULONGLONG elapsed = GetTickCount64() - state->AnimStartTick;
    double progress = state->AnimDuration > 0 ? (double)elapsed / (double)state->AnimDuration : 1.0;
    if (progress > 1.0) {
        progress = 1.0;
    }
    double eased = EaseOutCubic(progress);

    RECT rect;
    rect.left = InterpolateValue(state->AnimFrom.left, state->AnimTo.left, eased);
    rect.top = InterpolateValue(state->AnimFrom.top, state->AnimTo.top, eased);
    rect.right = InterpolateValue(state->AnimFrom.right, state->AnimTo.right, eased);
    rect.bottom = InterpolateValue(state->AnimFrom.bottom, state->AnimTo.bottom, eased);
    SetWindowRect(state->Window, &rect);

    if (progress >= 1.0) {
        SetWindowRect(state->Window, &state->AnimTo);
        state->IsAnimating = FALSE;
        KillTimer(state->Window, TimerIdAnimation);
        InvalidateRect(state->Window, NULL, TRUE);
        if (state->AnimExpanding) {
            ScheduleHideIfNeeded(state);
        } else {
            // 完全滑出屏幕后彻底隐藏窗口，并开始监测鼠标是否碰到屏幕边缘
            ShowWindow(state->Window, SW_HIDE);
            SetTimer(state->Window, TimerIdEdgeMonitor, EdgeMonitorIntervalMs, NULL);
        }
    }
}

static void ApplyVisibility(WindowState* state, BOOL expand, BOOL animate)
{
    if (state->Window == NULL) {
        return;
    }

    KillTimer(state->Window, TimerIdHideDelay);
    if (!expand) {
        // 收起时记住当前菜单状态（展开的菜单、滚动位置），只清理悬停与进行中的折叠动画
        state->HoverKind = HoverNone;
        state->HoverCategory = -1;
        state->HoverShortcut = -1;
        if (state->Window != NULL) {
            KillTimer(state->Window, TimerIdTooltip);
        }
        state->TooltipVisible = FALSE;
        KillTimer(state->Window, TimerIdExpandAnimation);
        for (int index = 0; index < state->Menu.CategoryCount; index++) {
            CategoryViewState* view = &state->CategoryViews[index];
            if (view->ExpandAnimating) {
                view->ExpandAnimating = FALSE;
                view->ExpandProgress = view->Expanded ? 1.0 : 0.0;
            }
        }
        ClampMenuScroll(state);
        if (IsShortcutPointerBusy(state)) {
            CancelShortcutDrag(state);
        }
        if (state->ScrollDragging) {
            state->ScrollDragging = FALSE;
            if (GetCapture() == state->Window) {
                ReleaseCapture();
            }
        }
    } else {
        KillTimer(state->Window, TimerIdEdgeMonitor);
        ShowWindow(state->Window, SW_SHOWNOACTIVATE);
    }

    RECT target = ComputePanelRect(state, expand);
    RECT current;
    GetWindowRect(state->Window, &current);
    state->ShouldShow = expand;
    if (expand) {
        StartTrackingMouse(state);
    }

    if (animate && state->Config.AnimationMs > 0 && !EqualRect(&current, &target)) {
        state->AnimFrom = current;
        state->AnimTo = target;
        state->AnimExpanding = expand;
        state->AnimDuration = (ULONG)state->Config.AnimationMs;
        state->AnimStartTick = GetTickCount64();
        state->IsAnimating = TRUE;
        SetTimer(state->Window, TimerIdAnimation, AnimationTimerIntervalMs, NULL);
    } else {
        KillTimer(state->Window, TimerIdAnimation);
        state->IsAnimating = FALSE;
        SetWindowRect(state->Window, &target);
        if (!expand) {
            ShowWindow(state->Window, SW_HIDE);
            SetTimer(state->Window, TimerIdEdgeMonitor, EdgeMonitorIntervalMs, NULL);
        }
    }

    InvalidateRect(state->Window, NULL, TRUE);
    LoggerInfo(L"窗体%ls（停靠=%ls，自动隐藏=%ls，动画=%ls）",
        expand ? L"滑出" : L"滑入",
        GetEdgeDisplayName(state->Config.Edge),
        state->Config.AutoHide ? L"开启" : L"关闭",
        state->IsAnimating ? L"进行中" : L"无");

    if (expand) {
        ScheduleHideIfNeeded(state);
    }
}

// 隐藏状态下轮询鼠标位置：鼠标碰到停靠边缘的触发区时滑出窗体
static void OnEdgeMonitorTimer(WindowState* state)
{
    if (state->Window == NULL || state->ShouldShow || state->IsAnimating || state->IsDragging || state->MenuOpen ||
        IsShortcutPointerBusy(state)) {
        return;
    }
    POINT cursor;
    if (!GetCursorPos(&cursor)) {
        return;
    }
    RECT work = GetTargetWorkArea(state);
    int threshold = ScaleValue(state, BaseEdgeTriggerSize);
    if (threshold < 1) {
        threshold = 1;
    }

    BOOL inHotZone = FALSE;
    switch (state->Config.Edge) {
    case DockEdgeLeft:
        inHotZone = cursor.x >= work.left - threshold && cursor.x <= work.left + threshold &&
            cursor.y >= work.top && cursor.y < work.bottom;
        break;
    case DockEdgeTop:
        inHotZone = cursor.y >= work.top - threshold && cursor.y <= work.top + threshold &&
            cursor.x >= work.left && cursor.x < work.right;
        break;
    case DockEdgeBottom:
        inHotZone = cursor.y >= work.bottom - threshold && cursor.y <= work.bottom + threshold &&
            cursor.x >= work.left && cursor.x < work.right;
        break;
    case DockEdgeRight:
    default:
        inHotZone = cursor.x >= work.right - threshold && cursor.x <= work.right + threshold &&
            cursor.y >= work.top && cursor.y < work.bottom;
        break;
    }

    if (inHotZone) {
        KillTimer(state->Window, TimerIdEdgeMonitor);
        LoggerInfo(L"鼠标碰到%ls，窗体滑出", GetEdgeDisplayName(state->Config.Edge));
        ApplyVisibility(state, TRUE, TRUE);
    }
}

// ---------------------------------------------------------------------------
// 折叠菜单布局（分类 + 内嵌快捷方式，一次遍历得到所有可见行）
// ---------------------------------------------------------------------------

static BOOL IsAnyCategoryAnimating(const WindowState* state)
{
    for (int index = 0; index < state->Menu.CategoryCount; index++) {
        if (state->CategoryViews[index].ExpandAnimating) {
            return TRUE;
        }
    }
    return FALSE;
}

static void AppendVisibleRow(MenuLayout* layout, const MenuRowLayout* row)
{
    if (layout->RowCount >= MaxVisibleMenuRows) {
        return;
    }
    RECT visible;
    if (!IntersectRect(&visible, &row->Rect, &row->ClipRect)) {
        return;
    }
    if (visible.bottom <= layout->ListRect.top || visible.top >= layout->ListRect.bottom) {
        return;
    }
    layout->Rows[layout->RowCount++] = *row;
}

static void ComputeMenuLayout(const WindowState* state, MenuLayout* layout)
{
    ZeroMemory(layout, sizeof(*layout));

    RECT client;
    GetClientRect(state->Window, &client);
    int width = client.right - client.left;
    int height = client.bottom - client.top;
    int titleHeight = ScaleValue(state, BaseTitleBarHeight);
    int padding = ScaleValue(state, BaseMenuPadding);
    int categoryHeight = ScaleValue(state, BaseMenuRowHeight);
    int tileWidthMin = ScaleValue(state, BaseShortcutTileWidth);
    int tileHeight = ScaleValue(state, BaseShortcutTileHeight);
    int tileGap = ScaleValue(state, BaseShortcutTileGap);
    int deleteSize = ScaleValue(state, BaseShortcutDeleteSize);
    int rowGap = ScaleValue(state, BaseMenuRowGap);
    int indent = ScaleValue(state, BaseChildIndent);
    int chevronWidth = ScaleValue(state, BaseMenuChevronWidth);
    int scrollbarWidth = ScaleValue(state, BaseScrollbarWidth);
    int scrollbarGap = ScaleValue(state, BaseScrollbarGap);

    layout->AddButtonRect = GetTitleAddButtonRect(state);
    layout->ListRect.left = padding;
    layout->ListRect.top = titleHeight + padding;
    // 右侧预留垂直滚动条的位置
    layout->ListRect.right = width - padding - scrollbarWidth - scrollbarGap;
    if (layout->ListRect.right < layout->ListRect.left) {
        layout->ListRect.right = layout->ListRect.left;
    }
    layout->ListRect.bottom = height - padding;
    if (layout->ListRect.bottom < layout->ListRect.top) {
        layout->ListRect.bottom = layout->ListRect.top;
    }

    int listHeight = layout->ListRect.bottom - layout->ListRect.top;
    int offsetY = layout->ListRect.top - state->MenuScroll;
    int contentY = 0;

    for (int categoryIndex = 0; categoryIndex < state->Menu.CategoryCount; categoryIndex++) {
        const MenuCategory* category = &state->Menu.Categories[categoryIndex];
        const CategoryViewState* view = &state->CategoryViews[categoryIndex];
        double progress = view->ExpandProgress;
        if (progress < 0.0) {
            progress = 0.0;
        }
        if (progress > 1.0) {
            progress = 1.0;
        }

        // 一级行：分类
        MenuRowLayout categoryRow;
        ZeroMemory(&categoryRow, sizeof(categoryRow));
        categoryRow.Kind = MenuRowCategory;
        categoryRow.CategoryIndex = categoryIndex;
        categoryRow.ShortcutIndex = -1;
        categoryRow.Rect.left = layout->ListRect.left;
        categoryRow.Rect.top = offsetY + contentY;
        categoryRow.Rect.right = layout->ListRect.right;
        categoryRow.Rect.bottom = categoryRow.Rect.top + categoryHeight;
        categoryRow.ClipRect = layout->ListRect;
        categoryRow.DeleteRect.right = categoryRow.Rect.right - chevronWidth;
        categoryRow.DeleteRect.left = categoryRow.DeleteRect.right - categoryHeight;
        categoryRow.DeleteRect.top = categoryRow.Rect.top;
        categoryRow.DeleteRect.bottom = categoryRow.Rect.bottom;
        categoryRow.ChevronRect.left = categoryRow.DeleteRect.right;
        categoryRow.ChevronRect.top = categoryRow.Rect.top;
        categoryRow.ChevronRect.right = categoryRow.Rect.right;
        categoryRow.ChevronRect.bottom = categoryRow.Rect.bottom;
        AppendVisibleRow(layout, &categoryRow);
        contentY += categoryHeight + rowGap;

        // 二级子项：图标网格（快捷方式图标 + 末尾“＋ 添加快捷方式”图标）
        int blockTop = contentY;
        int areaLeft = layout->ListRect.left + indent;
        int areaWidth = layout->ListRect.right - areaLeft;
        int columns = tileWidthMin > 0 ? areaWidth / tileWidthMin : 1;
        if (columns < 1) {
            columns = 1;
        }
        int cellWidth = areaWidth > 0 ? areaWidth / columns : 0;
        int tileCount = category->ShortcutCount + 1;
        int gridRows = (tileCount + columns - 1) / columns;
        int blockFullHeight = gridRows * (tileHeight + rowGap);
        if (progress > 0.0) {
            int blockVisibleHeight = (int)(blockFullHeight * progress + 0.5);
            RECT blockClip = layout->ListRect;
            int blockDeviceTop = offsetY + blockTop;
            if (blockClip.top < blockDeviceTop) {
                blockClip.top = blockDeviceTop;
            }
            if (blockClip.bottom > blockDeviceTop + blockVisibleHeight) {
                blockClip.bottom = blockDeviceTop + blockVisibleHeight;
            }
            if (blockClip.bottom < blockClip.top) {
                blockClip.bottom = blockClip.top;
            }

            for (int tileIndex = 0; tileIndex < tileCount; tileIndex++) {
                int rowIndex = tileIndex / columns;
                int columnIndex = tileIndex % columns;

                MenuRowLayout tileRow;
                ZeroMemory(&tileRow, sizeof(tileRow));
                tileRow.CategoryIndex = categoryIndex;
                tileRow.ClipRect = blockClip;
                tileRow.Rect.left = areaLeft + columnIndex * cellWidth;
                tileRow.Rect.top = offsetY + blockTop + rowIndex * (tileHeight + rowGap);
                tileRow.Rect.right = tileRow.Rect.left + cellWidth - tileGap;
                if (tileRow.Rect.right < tileRow.Rect.left) {
                    tileRow.Rect.right = tileRow.Rect.left;
                }
                tileRow.Rect.bottom = tileRow.Rect.top + tileHeight;

                if (tileIndex < category->ShortcutCount) {
                    tileRow.Kind = MenuRowShortcut;
                    tileRow.ShortcutIndex = tileIndex;
                    tileRow.DeleteRect.right = tileRow.Rect.right - ScaleValue(state, 2);
                    tileRow.DeleteRect.left = tileRow.DeleteRect.right - deleteSize;
                    tileRow.DeleteRect.top = tileRow.Rect.top + ScaleValue(state, 2);
                    tileRow.DeleteRect.bottom = tileRow.DeleteRect.top + deleteSize;
                } else {
                    tileRow.Kind = MenuRowAddShortcut;
                    tileRow.ShortcutIndex = -1;
                }
                AppendVisibleRow(layout, &tileRow);
            }
        }

        contentY += (int)(blockFullHeight * progress + 0.5);
    }

    int contentHeight = state->Menu.CategoryCount > 0 ? contentY - rowGap : 0;
    if (contentHeight < 0) {
        contentHeight = 0;
    }
    layout->MaxScroll = contentHeight > listHeight ? contentHeight - listHeight : 0;

    int pageScroll = listHeight - categoryHeight;
    if (pageScroll < categoryHeight + rowGap) {
        pageScroll = categoryHeight + rowGap;
    }
    layout->PageScroll = pageScroll;

    // 垂直滚动条：仅在内容超出可视区域时显示
    if (layout->MaxScroll > 0) {
        layout->ScrollTrackRect.left = width - padding - scrollbarWidth;
        layout->ScrollTrackRect.top = layout->ListRect.top;
        layout->ScrollTrackRect.right = width - padding;
        layout->ScrollTrackRect.bottom = layout->ListRect.bottom;

        int trackHeight = layout->ScrollTrackRect.bottom - layout->ScrollTrackRect.top;
        int thumbHeight = trackHeight > 0 ? trackHeight * trackHeight / (trackHeight + layout->MaxScroll) : 0;
        int minThumbHeight = ScaleValue(state, 24);
        if (thumbHeight < minThumbHeight) {
            thumbHeight = minThumbHeight;
        }
        if (thumbHeight > trackHeight) {
            thumbHeight = trackHeight;
        }
        int clampedScroll = state->MenuScroll;
        if (clampedScroll < 0) {
            clampedScroll = 0;
        }
        if (clampedScroll > layout->MaxScroll) {
            clampedScroll = layout->MaxScroll;
        }
        int thumbTop = layout->ScrollTrackRect.top;
        if (trackHeight > thumbHeight) {
            thumbTop += (trackHeight - thumbHeight) * clampedScroll / layout->MaxScroll;
        }
        layout->ScrollThumbRect.left = layout->ScrollTrackRect.left;
        layout->ScrollThumbRect.top = thumbTop;
        layout->ScrollThumbRect.right = layout->ScrollTrackRect.right;
        layout->ScrollThumbRect.bottom = thumbTop + thumbHeight;
    }
}

static void ClampMenuScroll(WindowState* state)
{
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);
    if (state->MenuScroll < 0) {
        state->MenuScroll = 0;
    }
    if (state->MenuScroll > layout.MaxScroll) {
        state->MenuScroll = layout.MaxScroll;
    }
}

// 垂直滚动：delta > 0 向下滚动，delta < 0 向上滚动
static void ScrollMenuBy(WindowState* state, int delta)
{
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);
    if (layout.MaxScroll <= 0) {
        state->MenuScroll = 0;
        return;
    }
    int newScroll = state->MenuScroll + delta;
    if (newScroll < 0) {
        newScroll = 0;
    }
    if (newScroll > layout.MaxScroll) {
        newScroll = layout.MaxScroll;
    }
    if (newScroll != state->MenuScroll) {
        state->MenuScroll = newScroll;
        state->HoverKind = HoverNone;
        state->HoverCategory = -1;
        state->HoverShortcut = -1;
        InvalidateRect(state->Window, NULL, FALSE);
    }
}

// 低层鼠标滚轮钩子：悬停展开但窗体未获得焦点时，滚轮仍可滚动菜单
static LRESULT CALLBACK MouseWheelHookProc(int code, WPARAM wParam, LPARAM lParam)
{
    if (code == HC_ACTION && wParam == WM_MOUSEWHEEL) {
        WindowState* state = MainWindowState;
        if (state != NULL && state->Window != NULL && state->ShouldShow && !state->ModalDialogOpen &&
            !state->ScrollDragging && !IsShortcutPointerBusy(state) && IsWindowVisible(state->Window) &&
            GetForegroundWindow() != state->Window) {
            const MSLLHOOKSTRUCT* info = (const MSLLHOOKSTRUCT*)lParam;
            RECT rect;
            if (info != NULL && GetWindowRect(state->Window, &rect) && PtInRect(&rect, info->pt)) {
                int delta = (int)(short)HIWORD(info->mouseData);
                int lines = delta / WHEEL_DELTA;
                if (lines == 0) {
                    lines = delta > 0 ? 1 : -1;
                }
                int step = ScaleValue(state, BaseMenuRowHeight) + ScaleValue(state, BaseMenuRowGap);
                ScrollMenuBy(state, -lines * step);
                return 1; // 已处理，阻止滚轮传给前台其它窗口
            }
        }
    }
    return CallNextHookEx(MouseWheelHook, code, wParam, lParam);
}

static void BeginScrollDrag(WindowState* state, int cursorY)
{
    state->ScrollDragging = TRUE;
    state->ScrollDragStartY = cursorY;
    state->ScrollDragStartScroll = state->MenuScroll;
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    SetCapture(state->Window);
    InvalidateRect(state->Window, NULL, FALSE);
}

static void UpdateScrollDrag(WindowState* state, int cursorY)
{
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);
    if (layout.MaxScroll <= 0) {
        return;
    }
    int trackHeight = layout.ScrollTrackRect.bottom - layout.ScrollTrackRect.top;
    int thumbHeight = layout.ScrollThumbRect.bottom - layout.ScrollThumbRect.top;
    int travel = trackHeight - thumbHeight;
    if (travel <= 0) {
        return;
    }
    int deltaY = cursorY - state->ScrollDragStartY;
    int newScroll = state->ScrollDragStartScroll + deltaY * layout.MaxScroll / travel;
    if (newScroll < 0) {
        newScroll = 0;
    }
    if (newScroll > layout.MaxScroll) {
        newScroll = layout.MaxScroll;
    }
    if (newScroll != state->MenuScroll) {
        state->MenuScroll = newScroll;
        InvalidateRect(state->Window, NULL, FALSE);
    }
}

// ---------------------------------------------------------------------------
// 折叠 / 展开动画
// ---------------------------------------------------------------------------

static void OnExpandTimer(WindowState* state)
{
    if (state->Window == NULL) {
        return;
    }
    BOOL anyAnimating = FALSE;
    for (int index = 0; index < state->Menu.CategoryCount; index++) {
        CategoryViewState* view = &state->CategoryViews[index];
        if (!view->ExpandAnimating) {
            continue;
        }
        ULONGLONG elapsed = GetTickCount64() - view->ExpandStartTick;
        double progress = view->ExpandDurationMs > 0 ? (double)elapsed / (double)view->ExpandDurationMs : 1.0;
        if (progress > 1.0) {
            progress = 1.0;
        }
        double eased = EaseOutCubic(progress);
        double target = view->Expanded ? 1.0 : 0.0;
        view->ExpandProgress = view->ExpandFrom + (target - view->ExpandFrom) * eased;
        if (progress >= 1.0) {
            view->ExpandProgress = target;
            view->ExpandAnimating = FALSE;
        } else {
            anyAnimating = TRUE;
        }
    }
    if (!anyAnimating) {
        KillTimer(state->Window, TimerIdExpandAnimation);
    }
    ClampMenuScroll(state);
    InvalidateRect(state->Window, NULL, FALSE);
}

static void ToggleCategoryExpand(WindowState* state, int categoryIndex)
{
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    CategoryViewState* view = &state->CategoryViews[categoryIndex];
    ULONGLONG now = GetTickCount64();
    ULONG duration = (ULONG)state->Config.AnimationMs;
    BOOL willExpand = !view->Expanded;

    // 一次只展开一个：展开当前菜单前先折叠其他已展开的菜单
    if (willExpand) {
        for (int index = 0; index < state->Menu.CategoryCount; index++) {
            if (index == categoryIndex) {
                continue;
            }
            CategoryViewState* other = &state->CategoryViews[index];
            if (!other->Expanded && other->ExpandProgress <= 0.0) {
                continue;
            }
            other->Expanded = FALSE;
            other->ExpandFrom = other->ExpandProgress;
            other->ExpandStartTick = now;
            other->ExpandDurationMs = duration;
            if (duration == 0) {
                other->ExpandAnimating = FALSE;
                other->ExpandProgress = 0.0;
            } else if (other->ExpandProgress > 0.0) {
                other->ExpandAnimating = TRUE;
            } else {
                other->ExpandAnimating = FALSE;
            }
        }
    }

    view->Expanded = willExpand;
    view->ExpandFrom = view->ExpandProgress;
    view->ExpandStartTick = now;
    view->ExpandDurationMs = duration;

    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;

    if (duration == 0) {
        view->ExpandAnimating = FALSE;
        view->ExpandProgress = view->Expanded ? 1.0 : 0.0;
    } else {
        view->ExpandAnimating = TRUE;
    }

    if (IsAnyCategoryAnimating(state)) {
        SetTimer(state->Window, TimerIdExpandAnimation, AnimationTimerIntervalMs, NULL);
        InvalidateRect(state->Window, NULL, FALSE);
    } else {
        KillTimer(state->Window, TimerIdExpandAnimation);
        ClampMenuScroll(state);
        InvalidateRect(state->Window, NULL, TRUE);
    }

    LoggerInfo(L"菜单“%ls”%ls", state->Menu.Categories[categoryIndex].Name, view->Expanded ? L"展开" : L"折叠");
}

// 双击重命名时静默还原第一次单击产生的展开/折叠（无动画、无日志）
static void RevertLastCategoryToggle(WindowState* state, int categoryIndex)
{
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    CategoryViewState* view = &state->CategoryViews[categoryIndex];
    view->Expanded = !view->Expanded;
    view->ExpandAnimating = FALSE;
    view->ExpandProgress = view->Expanded ? 1.0 : 0.0;
    if (!IsAnyCategoryAnimating(state)) {
        KillTimer(state->Window, TimerIdExpandAnimation);
    }
    ClampMenuScroll(state);
    InvalidateRect(state->Window, NULL, TRUE);
}

// ---------------------------------------------------------------------------
// 悬停与点击
// ---------------------------------------------------------------------------

static BOOL UpdateHoverState(WindowState* state, POINT point)
{
    int newKind = HoverNone;
    int newCategory = -1;
    int newShortcut = -1;

    MenuLayout layout;
    ComputeMenuLayout(state, &layout);

    RECT pinButton = GetTitlePinButtonRect(state);
    if (PtInRect(&layout.AddButtonRect, point)) {
        newKind = HoverAddButton;
    } else if (PtInRect(&pinButton, point)) {
        newKind = HoverPinButton;
    } else if (layout.MaxScroll > 0 && PtInRect(&layout.ScrollThumbRect, point)) {
        newKind = HoverScrollThumb;
    } else if (layout.MaxScroll > 0 && PtInRect(&layout.ScrollTrackRect, point)) {
        newKind = HoverScrollTrack;
    } else if (!IsAnyCategoryAnimating(state)) {
        for (int index = 0; index < layout.RowCount; index++) {
            const MenuRowLayout* row = &layout.Rows[index];
            if (!PtInRect(&row->Rect, point) || !PtInRect(&row->ClipRect, point)) {
                continue;
            }
            if (row->Kind == MenuRowAddShortcut) {
                newKind = HoverAddShortcut;
                newCategory = row->CategoryIndex;
            } else if (PtInRect(&row->DeleteRect, point)) {
                newKind = HoverDeleteButton;
                newCategory = row->CategoryIndex;
                newShortcut = row->ShortcutIndex;
            } else {
                newKind = HoverMenuItem;
                newCategory = row->CategoryIndex;
                newShortcut = row->ShortcutIndex;
            }
            break;
        }
    }

    if (newKind != state->HoverKind || newCategory != state->HoverCategory || newShortcut != state->HoverShortcut) {
        state->HoverKind = newKind;
        state->HoverCategory = newCategory;
        state->HoverShortcut = newShortcut;
        // 标题栏按钮：悬停片刻后显示悬浮提示
        if (state->Window != NULL) {
            KillTimer(state->Window, TimerIdTooltip);
        }
        state->TooltipVisible = FALSE;
        if ((newKind == HoverAddButton || newKind == HoverPinButton) && state->Window != NULL) {
            SetTimer(state->Window, TimerIdTooltip, 450, NULL);
        }
        return TRUE;
    }
    return FALSE;
}

// ---------------------------------------------------------------------------
// 快捷方式拖动排序
// ---------------------------------------------------------------------------

// 点到矩形的最近距离平方（点在矩形内时为 0）
static long DistanceToRectSquared(const RECT* rect, POINT point)
{
    long dx = 0;
    long dy = 0;
    if (point.x < rect->left) {
        dx = rect->left - point.x;
    } else if (point.x > rect->right) {
        dx = point.x - rect->right;
    }
    if (point.y < rect->top) {
        dy = rect->top - point.y;
    } else if (point.y > rect->bottom) {
        dy = point.y - rect->bottom;
    }
    return dx * dx + dy * dy;
}

// 根据鼠标位置查找放置目标：其它分类标题行（追加到末尾）或当前展开分类的最近网格槽位。
// outSlot 为网格槽位：0..ShortcutCount-1 表示某个快捷方式，ShortcutCount 表示“＋ 添加”槽。
static BOOL FindShortcutDropTarget(const WindowState* state, POINT point, int* outCategory, int* outSlot, BOOL* outOnHeader)
{
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);

    // 其它分类标题行：拖到标题上表示追加到该分类末尾
    for (int index = 0; index < layout.RowCount; index++) {
        const MenuRowLayout* row = &layout.Rows[index];
        if (row->Kind != MenuRowCategory || row->CategoryIndex == state->DragCategory) {
            continue;
        }
        if (PtInRect(&row->Rect, point) && PtInRect(&row->ClipRect, point)) {
            *outCategory = row->CategoryIndex;
            *outSlot = state->Menu.Categories[row->CategoryIndex].ShortcutCount;
            *outOnHeader = TRUE;
            return TRUE;
        }
    }

    // 展开分类的图标网格：按到格子边缘的距离找最近槽位（包含格子间隙）
    int bestCategory = -1;
    int bestSlot = -1;
    long bestDistance = 0x7FFFFFFFL;
    for (int index = 0; index < layout.RowCount; index++) {
        const MenuRowLayout* row = &layout.Rows[index];
        if (row->Kind != MenuRowShortcut && row->Kind != MenuRowAddShortcut) {
            continue;
        }
        if (!PtInRect(&row->ClipRect, point)) {
            continue;
        }
        long distance = DistanceToRectSquared(&row->Rect, point);
        if (distance < bestDistance) {
            bestDistance = distance;
            bestCategory = row->CategoryIndex;
            bestSlot = row->Kind == MenuRowShortcut
                ? row->ShortcutIndex
                : state->Menu.Categories[row->CategoryIndex].ShortcutCount;
        }
    }
    if (bestCategory < 0) {
        return FALSE;
    }
    *outCategory = bestCategory;
    *outSlot = bestSlot;
    *outOnHeader = FALSE;
    return TRUE;
}

// 把当前鼠标位置换算为有效的移动目标（同一位置或目标已满时视为无目标）
static void UpdateDragTarget(WindowState* state)
{
    state->DragTargetValid = FALSE;
    if (!state->ShortcutDragActive) {
        return;
    }
    int category = -1;
    int slot = -1;
    BOOL onHeader = FALSE;
    if (!FindShortcutDropTarget(state, state->DragCursor, &category, &slot, &onHeader)) {
        return;
    }
    if (category == state->DragCategory) {
        int count = state->Menu.Categories[category].ShortcutCount;
        int finalIndex = slot >= count ? count - 1 : slot; // 落到“＋ 添加”槽 = 移到末尾
        if (finalIndex < 0 || finalIndex == state->DragShortcut) {
            return; // 原地不动
        }
        state->DragTargetValid = TRUE;
        state->DragTargetOnHeader = FALSE;
        state->DragTargetCategory = category;
        state->DragTargetSlot = slot;
        state->DragTargetIndex = finalIndex;
    } else {
        const MenuCategory* destination = &state->Menu.Categories[category];
        if (destination->ShortcutCount >= MaxMenuShortcuts) {
            return;
        }
        state->DragTargetValid = TRUE;
        state->DragTargetOnHeader = TRUE;
        state->DragTargetCategory = category;
        state->DragTargetSlot = destination->ShortcutCount;
        state->DragTargetIndex = destination->ShortcutCount; // 追加到末尾
    }
}

static void UpdateDragAutoScroll(WindowState* state)
{
    int direction = 0;
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);
    int margin = ScaleValue(state, DragAutoScrollMargin);
    if ((state->ShortcutDragActive || state->CategoryDragActive) && layout.MaxScroll > 0) {
        if (state->DragCursor.y < layout.ListRect.top + margin && state->MenuScroll > 0) {
            direction = -1;
        } else if (state->DragCursor.y > layout.ListRect.bottom - margin && state->MenuScroll < layout.MaxScroll) {
            direction = 1;
        }
    }
    state->DragScrollDirection = direction;
    if (direction != 0 && !state->DragScrollTimerActive && state->Window != NULL) {
        SetTimer(state->Window, TimerIdDragScroll, DragScrollIntervalMs, NULL);
        state->DragScrollTimerActive = TRUE;
    } else if (direction == 0 && state->DragScrollTimerActive) {
        if (state->Window != NULL) {
            KillTimer(state->Window, TimerIdDragScroll);
        }
        state->DragScrollTimerActive = FALSE;
    }
}

static void UpdateDragAutoScroll(WindowState* state);
static void UpdateCategoryDragTarget(WindowState* state);

static void OnDragScrollTimer(WindowState* state)
{
    if ((!state->ShortcutDragActive && !state->CategoryDragActive) ||
        state->DragScrollDirection == 0 || state->Window == NULL) {
        if (state->Window != NULL) {
            KillTimer(state->Window, TimerIdDragScroll);
        }
        state->DragScrollTimerActive = FALSE;
        return;
    }
    ScrollMenuBy(state, state->DragScrollDirection * ScaleValue(state, DragAutoScrollStep));
    if (state->CategoryDragActive) {
        UpdateCategoryDragTarget(state);
    } else {
        UpdateDragTarget(state);
    }
    InvalidateRect(state->Window, NULL, FALSE);
}

static void InvalidateDragScrollTimer(WindowState* state)
{
    if (state->Window != NULL) {
        KillTimer(state->Window, TimerIdDragScroll);
    }
    state->DragScrollTimerActive = FALSE;
    state->DragScrollDirection = 0;
}

static void ReleasePointerCapture(WindowState* state)
{
    if (state->Window != NULL && GetCapture() == state->Window) {
        ReleaseCapture();
    }
}

// 左键按在快捷方式图标上：先记录为“待拖动”，松开时若未移动则视为单击启动
static void BeginShortcutPointer(WindowState* state, int categoryIndex, int shortcutIndex, POINT point, const RECT* tileRect)
{
    state->PointerDownActive = TRUE;
    state->PointerDownIsCategory = FALSE;
    state->PointerCategory = categoryIndex;
    state->PointerShortcut = shortcutIndex;
    state->PointerDownPoint = point;
    state->PointerDownTileRect = *tileRect;
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    if (state->Window != NULL) {
        KillTimer(state->Window, TimerIdHideDelay);
        KillTimer(state->Window, TimerIdTooltip);
    }
    state->TooltipVisible = FALSE;
    SetCapture(state->Window);
    InvalidateRect(state->Window, NULL, FALSE);
}

// 左键按在分类标题行上：松开未移动 = 展开/折叠，移动超过阈值 = 拖动调整菜单顺序
static void BeginCategoryPointer(WindowState* state, int categoryIndex, POINT point, const RECT* rowRect)
{
    state->PointerDownActive = TRUE;
    state->PointerDownIsCategory = TRUE;
    state->PointerCategory = categoryIndex;
    state->PointerShortcut = -1;
    state->PointerDownPoint = point;
    state->PointerDownTileRect = *rowRect;
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    if (state->Window != NULL) {
        KillTimer(state->Window, TimerIdHideDelay);
        KillTimer(state->Window, TimerIdTooltip);
    }
    state->TooltipVisible = FALSE;
    SetCapture(state->Window);
    InvalidateRect(state->Window, NULL, FALSE);
}

// 记录拖动目标状态，用于判断鼠标移动是否改变了放置目标（仅在变化时重绘主窗体）
typedef struct DragTargetSnapshot {
    BOOL Valid;
    BOOL OnHeader;
    int Category;
    int Slot;
} DragTargetSnapshot;

static DragTargetSnapshot CaptureDragTarget(const WindowState* state)
{
    DragTargetSnapshot snapshot;
    snapshot.Valid = state->DragTargetValid;
    snapshot.OnHeader = state->DragTargetOnHeader;
    snapshot.Category = state->DragTargetCategory;
    snapshot.Slot = state->DragTargetSlot;
    return snapshot;
}

static BOOL DragTargetChanged(const DragTargetSnapshot* before, const WindowState* state)
{
    return before->Valid != state->DragTargetValid ||
        (state->DragTargetValid &&
            (before->OnHeader != state->DragTargetOnHeader ||
             before->Category != state->DragTargetCategory ||
             before->Slot != state->DragTargetSlot));
}

static void StartShortcutDrag(WindowState* state, POINT point)
{
    state->PointerDownActive = FALSE;
    state->PointerDownIsCategory = FALSE;
    state->ShortcutDragActive = TRUE;
    state->DragCategory = state->PointerCategory;
    state->DragShortcut = state->PointerShortcut;
    state->DragGrabOffset.x = state->PointerDownPoint.x - state->PointerDownTileRect.left;
    state->DragGrabOffset.y = state->PointerDownPoint.y - state->PointerDownTileRect.top;
    state->DragTileSize.cx = state->PointerDownTileRect.right - state->PointerDownTileRect.left;
    state->DragTileSize.cy = state->PointerDownTileRect.bottom - state->PointerDownTileRect.top;
    state->DragCursor = point;
    state->DragTargetValid = FALSE;
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    UpdateDragTarget(state);
    UpdateDragAutoScroll(state);
    // 创建独立的半透明拖动浮窗；主窗体只需重绘一次（源图标变为占位）。
    // 若分层浮窗创建失败，浮层回退为在主窗体内绘制。
    CreateDragGhost(state);
    if (state->Window != NULL) {
        InvalidateRect(state->Window, NULL, FALSE);
    }
}

// 分类拖动目标：按光标相对各分类标题行中心的位置计算插入点（原下标，CategoryCount 表示末尾）
static int ComputeCategoryDropInsertBefore(const WindowState* state, const MenuLayout* layout)
{
    int count = state->Menu.CategoryCount;
    int insertBefore = count;
    for (int index = 0; index < layout->RowCount; index++) {
        const MenuRowLayout* row = &layout->Rows[index];
        if (row->Kind != MenuRowCategory) {
            continue;
        }
        int centerY = (row->Rect.top + row->Rect.bottom) / 2;
        if (state->DragCursor.y < centerY) {
            insertBefore = row->CategoryIndex;
            break;
        }
    }
    return insertBefore;
}

static void UpdateCategoryDragTarget(WindowState* state)
{
    state->CategoryDragTargetValid = FALSE;
    if (!state->CategoryDragActive) {
        return;
    }
    int count = state->Menu.CategoryCount;
    if (count < 2 || state->CategoryDragIndex < 0 || state->CategoryDragIndex >= count) {
        return;
    }
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);
    if (state->DragCursor.y < layout.ListRect.top || state->DragCursor.y >= layout.ListRect.bottom) {
        return; // 拖出列表区域：无放置目标
    }
    int insertBefore = ComputeCategoryDropInsertBefore(state, &layout);
    int finalIndex = insertBefore;
    if (finalIndex > count) {
        finalIndex = count;
    }
    if (finalIndex > state->CategoryDragIndex) {
        finalIndex--;
    }
    if (finalIndex < 0) {
        finalIndex = 0;
    }
    if (finalIndex >= count) {
        finalIndex = count - 1;
    }
    if (finalIndex == state->CategoryDragIndex) {
        return; // 原地不动
    }
    state->CategoryDragTargetValid = TRUE;
    state->CategoryDragInsertBefore = insertBefore;
    state->CategoryDragTargetIndex = finalIndex;
}

static void StartCategoryDrag(WindowState* state, POINT point)
{
    state->PointerDownActive = FALSE;
    state->PointerDownIsCategory = FALSE;
    state->CategoryDragActive = TRUE;
    state->CategoryDragIndex = state->PointerCategory;
    state->DragGrabOffset.x = state->PointerDownPoint.x - state->PointerDownTileRect.left;
    state->DragGrabOffset.y = state->PointerDownPoint.y - state->PointerDownTileRect.top;
    state->DragTileSize.cx = state->PointerDownTileRect.right - state->PointerDownTileRect.left;
    state->DragTileSize.cy = state->PointerDownTileRect.bottom - state->PointerDownTileRect.top;
    state->DragCursor = point;
    state->DragTargetValid = FALSE;
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    state->CategoryDragTargetValid = FALSE;
    state->CategoryDragInsertBefore = state->CategoryDragIndex;
    state->CategoryDragTargetIndex = state->CategoryDragIndex;
    UpdateCategoryDragTarget(state);
    UpdateDragAutoScroll(state);
    CreateDragGhost(state);
    if (state->Window != NULL) {
        InvalidateRect(state->Window, NULL, FALSE);
    }
}

static void FinishCategoryDrag(WindowState* state)
{
    int sourceIndex = state->CategoryDragIndex;
    wchar_t movedName[MenuNameCapacity];
    movedName[0] = L'\0';
    if (sourceIndex >= 0 && sourceIndex < state->Menu.CategoryCount) {
        StringCchCopyW(movedName, ARRAYSIZE(movedName), state->Menu.Categories[sourceIndex].Name);
    }
    UpdateCategoryDragTarget(state);
    int targetIndex = state->CategoryDragTargetIndex;
    BOOL moved = FALSE;
    if (state->CategoryDragTargetValid && targetIndex != sourceIndex) {
        moved = MenuStoreMoveCategory(&state->Menu, sourceIndex, targetIndex);
        if (moved) {
            // 视图状态（展开/折叠动画进度）随分类一起移动
            CategoryViewState movedView = state->CategoryViews[sourceIndex];
            if (sourceIndex < targetIndex) {
                for (int index = sourceIndex; index < targetIndex; index++) {
                    state->CategoryViews[index] = state->CategoryViews[index + 1];
                }
            } else {
                for (int index = sourceIndex; index > targetIndex; index--) {
                    state->CategoryViews[index] = state->CategoryViews[index - 1];
                }
            }
            state->CategoryViews[targetIndex] = movedView;
        }
    }
    state->CategoryDragActive = FALSE;
    state->CategoryDragTargetValid = FALSE;
    state->DragTargetValid = FALSE;
    state->DragTargetOnHeader = FALSE;
    state->DragScrollDirection = 0;
    DestroyDragGhost(state);
    InvalidateDragScrollTimer(state);
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    ReleasePointerCapture(state);
    if (moved) {
        ClampMenuScroll(state);
        SaveMenuConfig(state);
        LoggerInfo(L"拖动排序菜单：“%ls”移动到第 %d 位", movedName, targetIndex + 1);
    }
    InvalidateRect(state->Window, NULL, TRUE);
}

static void UpdateShortcutPointerMove(WindowState* state, POINT point)
{
    if (state->ShortcutDragActive) {
        state->DragCursor = point;
        DragTargetSnapshot before = CaptureDragTarget(state);
        UpdateDragTarget(state);
        UpdateDragAutoScroll(state);
        // 幽灵浮窗直接跟随鼠标移动（不触发主窗体重绘），手感平滑无延迟
        MoveDragGhost(state);
        if (DragTargetChanged(&before, state) || state->DragGhostWindow == NULL) {
            if (state->Window != NULL) {
                InvalidateRect(state->Window, NULL, FALSE);
            }
        }
        return;
    }
    if (state->CategoryDragActive) {
        state->DragCursor = point;
        BOOL wasValid = state->CategoryDragTargetValid;
        int wasInsertBefore = state->CategoryDragInsertBefore;
        int wasTargetIndex = state->CategoryDragTargetIndex;
        UpdateCategoryDragTarget(state);
        UpdateDragAutoScroll(state);
        MoveDragGhost(state);
        BOOL changed = wasValid != state->CategoryDragTargetValid ||
            (state->CategoryDragTargetValid &&
                (wasInsertBefore != state->CategoryDragInsertBefore || wasTargetIndex != state->CategoryDragTargetIndex));
        if (changed || state->DragGhostWindow == NULL) {
            if (state->Window != NULL) {
                InvalidateRect(state->Window, NULL, FALSE);
            }
        }
        return;
    }
    if (state->PointerDownActive) {
        int thresholdX = GetSystemMetrics(SM_CXDRAG);
        int thresholdY = GetSystemMetrics(SM_CYDRAG);
        if (thresholdX < 4) {
            thresholdX = 4;
        }
        if (thresholdY < 4) {
            thresholdY = 4;
        }
        if (abs(point.x - state->PointerDownPoint.x) >= thresholdX ||
            abs(point.y - state->PointerDownPoint.y) >= thresholdY) {
            if (state->PointerDownIsCategory) {
                StartCategoryDrag(state, point);
            } else {
                StartShortcutDrag(state, point);
            }
        }
    }
}

static void FinishShortcutDrag(WindowState* state)
{
    int sourceCategory = state->DragCategory;
    int sourceShortcut = state->DragShortcut;
    wchar_t movedName[MenuNameCapacity];
    movedName[0] = L'\0';
    if (sourceCategory >= 0 && sourceCategory < state->Menu.CategoryCount) {
        const MenuCategory* category = &state->Menu.Categories[sourceCategory];
        if (sourceShortcut >= 0 && sourceShortcut < category->ShortcutCount) {
            StringCchCopyW(movedName, ARRAYSIZE(movedName), category->Shortcuts[sourceShortcut].Name);
        }
    }

    UpdateDragTarget(state);
    BOOL moved = FALSE;
    int targetCategory = state->DragTargetCategory;
    int targetIndex = state->DragTargetIndex;
    if (state->DragTargetValid) {
        moved = MenuStoreMoveShortcut(&state->Menu, sourceCategory, sourceShortcut, targetCategory, targetIndex);
    }

    state->ShortcutDragActive = FALSE;
    state->DragTargetValid = FALSE;
    state->DragTargetOnHeader = FALSE;
    state->DragScrollDirection = 0;
    DestroyDragGhost(state);
    InvalidateDragScrollTimer(state);
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    ReleasePointerCapture(state);

    if (moved) {
        ClampMenuScroll(state);
        SaveMenuConfig(state);
        if (sourceCategory == targetCategory) {
            LoggerInfo(L"拖动排序快捷方式：“%ls”移动到第 %d 位", movedName, targetIndex + 1);
        } else {
            LoggerInfo(L"拖动移动快捷方式：“%ls”移动到菜单“%ls”第 %d 位",
                movedName, state->Menu.Categories[targetCategory].Name, targetIndex + 1);
        }
    }
    InvalidateRect(state->Window, NULL, TRUE);
}

// 返回 TRUE 表示本次松开已被处理（启动 / 展开折叠 / 结束拖动），不再走普通点击逻辑
static BOOL FinishShortcutPointerUp(WindowState* state)
{
    if (state->ShortcutDragActive) {
        FinishShortcutDrag(state);
        return TRUE;
    }
    if (state->CategoryDragActive) {
        FinishCategoryDrag(state);
        return TRUE;
    }
    if (state->PointerDownActive) {
        int categoryIndex = state->PointerCategory;
        int shortcutIndex = state->PointerShortcut;
        BOOL isCategory = state->PointerDownIsCategory;
        state->PointerDownActive = FALSE;
        state->PointerDownIsCategory = FALSE;
        ReleasePointerCapture(state);
        InvalidateRect(state->Window, NULL, FALSE);
        if (isCategory) {
            // 分类标题行：松开且未拖动 → 展开/折叠（双击重命名逻辑依赖 LastCategoryClick）
            state->LastCategoryClick = categoryIndex;
            ToggleCategoryExpand(state, categoryIndex);
        } else {
            LaunchShortcut(state, categoryIndex, shortcutIndex);
        }
        return TRUE;
    }
    return FALSE;
}

static void CancelShortcutDrag(WindowState* state)
{
    if (!IsShortcutPointerBusy(state)) {
        return;
    }
    state->PointerDownActive = FALSE;
    state->PointerDownIsCategory = FALSE;
    state->ShortcutDragActive = FALSE;
    state->CategoryDragActive = FALSE;
    state->CategoryDragTargetValid = FALSE;
    state->DragTargetValid = FALSE;
    state->DragTargetOnHeader = FALSE;
    DestroyDragGhost(state);
    InvalidateDragScrollTimer(state);
    ReleasePointerCapture(state);
    if (state->Window != NULL) {
        InvalidateRect(state->Window, NULL, FALSE);
    }
}

// 放置目标高亮框：柔和的强调色淡底 + 同色系细描边（与按压/启动反馈风格一致）
static void PaintDropIndicator(const WindowState* state, HDC dc, const RECT* rect)
{
    const ThemePalette* palette = &state->Palette;
    int diameter = ScaleValue(state, palette->CornerRadius <= 2 ? 4 : palette->CornerRadius * 2);
    int penWidth = ScaleValue(state, 2);
    if (penWidth < 2) {
        penWidth = 2;
    }
    HBRUSH brush = CreateSolidBrush(MixColor(palette->CardBackground, palette->AccentText, 0.10));
    HPEN pen = CreatePen(PS_SOLID, penWidth, MixColor(palette->AccentText, palette->CardBackground, 0.30));
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RECT inner = *rect;
    int inset = penWidth / 2;
    InflateRect(&inner, -inset, -inset);
    RoundRect(dc, inner.left, inner.top, inner.right, inner.bottom, diameter, diameter);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

static void HandleAddCategory(WindowState* state)
{
    if (state->Menu.CategoryCount >= MaxMenuCategories) {
        MessageBoxW(state->Window, L"菜单数量已达上限（最多 32 个）。", L"抽屉菜单", MB_OK | MB_ICONINFORMATION);
        return;
    }

    wchar_t nameText[MenuNameCapacity] = L"";
    wchar_t commandText[MenuPathCapacity] = L"";
    wchar_t iconText[MenuPathCapacity] = L"";

    // 输入框打开期间暂停自动收起
    state->MenuOpen = TRUE;
    state->ModalDialogOpen = TRUE;
    KillTimer(state->Window, TimerIdHideDelay);
    BOOL accepted = MenuItemDialogShow(state->Instance, state->Window, L"添加菜单", FALSE,
        nameText, ARRAYSIZE(nameText), commandText, ARRAYSIZE(commandText),
        iconText, ARRAYSIZE(iconText), &state->Config);
    state->ModalDialogOpen = FALSE;
    state->MenuOpen = FALSE;
    if (!accepted) {
        ScheduleHideIfNeeded(state);
        return;
    }

    if (!MenuStoreAddCategory(&state->Menu, nameText)) {
        MessageBoxW(state->Window, L"添加菜单失败：名称不能为空。", L"抽屉菜单", MB_OK | MB_ICONWARNING);
        ScheduleHideIfNeeded(state);
        return;
    }
    if (iconText[0] != L'\0') {
        MenuStoreSetCategoryIcon(&state->Menu, state->Menu.CategoryCount - 1, iconText);
        RemoveCategoryIconCacheEntry(state, iconText);
    }
    ZeroMemory(&state->CategoryViews[state->Menu.CategoryCount - 1], sizeof(CategoryViewState));

    MenuLayout layout;
    ComputeMenuLayout(state, &layout);
    state->MenuScroll = layout.MaxScroll; // 滚动到底部，显示新增菜单
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;

    SaveMenuConfig(state);
    LoggerInfo(L"添加菜单：%ls（图标：%ls）", nameText, iconText[0] != L'\0' ? iconText : L"默认");
    InvalidateRect(state->Window, NULL, TRUE);
    ScheduleHideIfNeeded(state);
}

static void HandleAddShortcut(WindowState* state, int categoryIndex)
{
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    if (state->Menu.Categories[categoryIndex].ShortcutCount >= MaxMenuShortcuts) {
        MessageBoxW(state->Window, L"快捷方式数量已达上限（每个菜单最多 32 个）。", L"抽屉菜单", MB_OK | MB_ICONINFORMATION);
        return;
    }

    wchar_t nameText[MenuNameCapacity] = L"";
    wchar_t commandText[MenuPathCapacity] = L"";

    state->MenuOpen = TRUE;
    state->ModalDialogOpen = TRUE;
    KillTimer(state->Window, TimerIdHideDelay);
    BOOL accepted = MenuItemDialogShow(state->Instance, state->Window, L"添加快捷方式", TRUE,
        nameText, ARRAYSIZE(nameText), commandText, ARRAYSIZE(commandText), NULL, 0, &state->Config);
    state->ModalDialogOpen = FALSE;
    state->MenuOpen = FALSE;
    if (!accepted) {
        ScheduleHideIfNeeded(state);
        return;
    }

    if (!MenuStoreAddShortcut(&state->Menu, categoryIndex, nameText, commandText)) {
        MessageBoxW(state->Window, L"添加快捷方式失败：名称不能为空。", L"抽屉菜单", MB_OK | MB_ICONWARNING);
        ScheduleHideIfNeeded(state);
        return;
    }

    ClampMenuScroll(state);
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;

    SaveMenuConfig(state);
    LoggerInfo(L"添加快捷方式：%ls（菜单：%ls，命令：%ls）",
        nameText, state->Menu.Categories[categoryIndex].Name, commandText);
    InvalidateRect(state->Window, NULL, TRUE);
    ScheduleHideIfNeeded(state);
}

// 删除前的确认提示（提示框期间暂停自动收起）
static BOOL ConfirmDelete(WindowState* state, const wchar_t* message)
{
    state->MenuOpen = TRUE;
    state->ModalDialogOpen = TRUE;
    KillTimer(state->Window, TimerIdHideDelay);
    int result = MessageBoxW(state->Window, message, L"删除确认",
        MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
    state->ModalDialogOpen = FALSE;
    state->MenuOpen = FALSE;
    ScheduleHideIfNeeded(state);
    return result == IDYES;
}

static void HandleRemoveMenuItem(WindowState* state, int categoryIndex, int shortcutIndex)
{
    wchar_t removedName[MenuNameCapacity];
    removedName[0] = L'\0';
    wchar_t confirmMessage[256];

    if (shortcutIndex < 0) {
        // 删除一级菜单（及其下所有快捷方式）
        if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
            return;
        }
        StringCchCopyW(removedName, ARRAYSIZE(removedName), state->Menu.Categories[categoryIndex].Name);
        int shortcutCount = state->Menu.Categories[categoryIndex].ShortcutCount;
        if (shortcutCount > 0) {
            StringCchPrintfW(confirmMessage, ARRAYSIZE(confirmMessage),
                L"确定要删除菜单“%ls”吗？\n该菜单下的 %d 个快捷方式也会一并删除。", removedName, shortcutCount);
        } else {
            StringCchPrintfW(confirmMessage, ARRAYSIZE(confirmMessage),
                L"确定要删除菜单“%ls”吗？", removedName);
        }
        if (!ConfirmDelete(state, confirmMessage)) {
            LoggerInfo(L"已取消删除菜单：%ls", removedName);
            return;
        }
        if (!MenuStoreRemoveCategory(&state->Menu, categoryIndex)) {
            return;
        }
        for (int index = categoryIndex; index < state->Menu.CategoryCount; index++) {
            state->CategoryViews[index] = state->CategoryViews[index + 1];
        }
        ZeroMemory(&state->CategoryViews[state->Menu.CategoryCount], sizeof(CategoryViewState));
        LoggerInfo(L"删除菜单：%ls", removedName);
    } else {
        // 删除二级快捷方式
        if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
            return;
        }
        const MenuCategory* category = &state->Menu.Categories[categoryIndex];
        if (shortcutIndex >= category->ShortcutCount) {
            return;
        }
        StringCchCopyW(removedName, ARRAYSIZE(removedName), category->Shortcuts[shortcutIndex].Name);
        StringCchPrintfW(confirmMessage, ARRAYSIZE(confirmMessage),
            L"确定要删除快捷方式“%ls”吗？", removedName);
        if (!ConfirmDelete(state, confirmMessage)) {
            LoggerInfo(L"已取消删除快捷方式：%ls", removedName);
            return;
        }
        if (!MenuStoreRemoveShortcut(&state->Menu, categoryIndex, shortcutIndex)) {
            return;
        }
        LoggerInfo(L"删除快捷方式：%ls", removedName);
    }

    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    ClampMenuScroll(state);
    SaveMenuConfig(state);
    InvalidateRect(state->Window, NULL, TRUE);
}

static void ShowLaunchStatus(WindowState* state, int categoryIndex, int shortcutIndex, BOOL failed, const wchar_t* text)
{
    state->LaunchFeedbackActive = TRUE;
    state->LaunchCategory = categoryIndex;
    state->LaunchShortcut = shortcutIndex;
    state->LaunchStatusFailed = failed;
    StringCchCopyW(state->LaunchStatusText, ARRAYSIZE(state->LaunchStatusText), text);
    if (state->Window != NULL) {
        KillTimer(state->Window, TimerIdLaunchStatus);
        SetTimer(state->Window, TimerIdLaunchStatus, 1800, NULL);
        InvalidateRect(state->Window, NULL, FALSE);
        UpdateWindow(state->Window); // 立即刷新，让用户在慢程序启动期间也能看到反馈
    }
}

static DWORD WINAPI LaunchWorkerThread(LPVOID parameter)
{
    LaunchRequest* request = (LaunchRequest*)parameter;
    HRESULT comResult = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    // ShellExecuteW 的 lpFile 只接受文件路径：命令里若带参数（如 "C:\App\app.exe" -arg），
    // 必须把路径与参数拆开分别传给 lpFile / lpParameters，否则会因找不到文件而启动失败。
    wchar_t executable[MenuPathCapacity];
    wchar_t arguments[MenuPathCapacity];
    SplitCommandForLaunch(request->Command, executable, ARRAYSIZE(executable), arguments, ARRAYSIZE(arguments));
    HINSTANCE result = ShellExecuteW(NULL, L"open", executable, arguments[0] != L'\0' ? arguments : NULL,
        NULL, SW_SHOWNORMAL);
    if (SUCCEEDED(comResult)) {
        CoUninitialize();
    }
    request->Result = (INT_PTR)result;
    if (request->Window == NULL || !PostMessageW(request->Window, LaunchResultMessage, 0, (LPARAM)request)) {
        HeapFree(GetProcessHeap(), 0, request);
    }
    return 0;
}

static void LaunchShortcut(WindowState* state, int categoryIndex, int shortcutIndex)
{
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    const MenuCategory* category = &state->Menu.Categories[categoryIndex];
    if (shortcutIndex < 0 || shortcutIndex >= category->ShortcutCount) {
        return;
    }
    const ShortcutItem* shortcut = &category->Shortcuts[shortcutIndex];
    if (shortcut->Command[0] == L'\0') {
        MessageBoxW(state->Window, L"该快捷方式未配置命令，无法启动。", L"抽屉菜单", MB_OK | MB_ICONINFORMATION);
        return;
    }

    // 点击后立刻给出"正在启动"反馈；ShellExecuteW 放到后台线程，避免慢程序阻塞界面
    wchar_t statusText[160];
    StringCchPrintfW(statusText, ARRAYSIZE(statusText), L"正在启动：%ls…", shortcut->Name);
    ShowLaunchStatus(state, categoryIndex, shortcutIndex, FALSE, statusText);

    LaunchRequest* request = (LaunchRequest*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(LaunchRequest));
    if (request == NULL) {
        StringCchPrintfW(statusText, ARRAYSIZE(statusText), L"启动失败：%ls", shortcut->Name);
        ShowLaunchStatus(state, categoryIndex, shortcutIndex, TRUE, statusText);
        LoggerError(L"启动快捷方式失败（内存不足）：%ls", shortcut->Name);
        return;
    }
    request->Window = state->Window;
    request->CategoryIndex = categoryIndex;
    request->ShortcutIndex = shortcutIndex;
    StringCchCopyW(request->Name, ARRAYSIZE(request->Name), shortcut->Name);
    StringCchCopyW(request->Command, ARRAYSIZE(request->Command), shortcut->Command);

    HANDLE thread = CreateThread(NULL, 0, LaunchWorkerThread, request, 0, NULL);
    if (thread != NULL) {
        CloseHandle(thread);
    } else {
        // 线程创建失败时退回同步调用（仍会通过消息回传结果）
        LaunchWorkerThread(request);
    }
}

// 拖入文件创建快捷方式：根据拖放位置判断目标一级菜单
static int FindDropTargetCategory(WindowState* state, POINT point)
{
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);
    for (int index = 0; index < layout.RowCount; index++) {
        const MenuRowLayout* row = &layout.Rows[index];
        if (PtInRect(&row->Rect, point) && PtInRect(&row->ClipRect, point)) {
            return row->CategoryIndex;
        }
    }
    // 未落在某一行上：使用当前展开的菜单
    for (int index = 0; index < state->Menu.CategoryCount; index++) {
        if (state->CategoryViews[index].Expanded) {
            return index;
        }
    }
    return -1;
}

static BOOL DropCategoryNameExists(const WindowState* state, const wchar_t* name)
{
    for (int index = 0; index < state->Menu.CategoryCount; index++) {
        if (lstrcmpiW(state->Menu.Categories[index].Name, name) == 0) {
            return TRUE;
        }
    }
    return FALSE;
}

static int CreateDropCategory(WindowState* state)
{
    if (state->Menu.CategoryCount >= MaxMenuCategories) {
        return -1;
    }
    wchar_t name[MenuNameCapacity];
    StringCchCopyW(name, ARRAYSIZE(name), L"拖入");
    int suffix = 2;
    while (DropCategoryNameExists(state, name) && suffix < 100) {
        StringCchPrintfW(name, ARRAYSIZE(name), L"拖入 %d", suffix++);
    }
    if (!MenuStoreAddCategory(&state->Menu, name)) {
        return -1;
    }
    int newIndex = state->Menu.CategoryCount - 1;
    ZeroMemory(&state->CategoryViews[newIndex], sizeof(CategoryViewState));
    return newIndex;
}

// 由文件路径生成快捷方式名称（优先使用资源管理器显示名）
static void BuildShortcutNameFromPath(const wchar_t* path, wchar_t* nameBuffer, int capacity)
{
    if (nameBuffer == NULL || capacity <= 0) {
        return;
    }
    nameBuffer[0] = L'\0';
    if (path == NULL || path[0] == L'\0') {
        return;
    }
    SHFILEINFOW fileInfo;
    ZeroMemory(&fileInfo, sizeof(fileInfo));
    if (SHGetFileInfoW(path, 0, &fileInfo, sizeof(fileInfo), SHGFI_DISPLAYNAME) != 0 &&
        fileInfo.szDisplayName[0] != L'\0') {
        StringCchCopyW(nameBuffer, (size_t)capacity, fileInfo.szDisplayName);
        return;
    }
    const wchar_t* baseName = path;
    for (const wchar_t* p = path; *p != L'\0'; p++) {
        if (*p == L'\\' || *p == L'/') {
            baseName = p + 1;
        }
    }
    StringCchCopyW(nameBuffer, (size_t)capacity, baseName);
    wchar_t* dot = wcsrchr(nameBuffer, L'.');
    if (dot != NULL && dot != nameBuffer) {
        *dot = L'\0';
    }
    if (nameBuffer[0] == L'\0') {
        StringCchCopyW(nameBuffer, (size_t)capacity, baseName);
    }
}

static void HandleDroppedFiles(WindowState* state, HDROP drop, POINT dropPoint)
{
    UINT fileCount = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
    if (fileCount == 0) {
        return;
    }

    int categoryIndex = FindDropTargetCategory(state, dropPoint);
    if (categoryIndex < 0) {
        categoryIndex = CreateDropCategory(state);
        if (categoryIndex < 0) {
            MessageBoxW(state->Window, L"菜单数量已达上限，无法创建新菜单。", L"拖入创建快捷方式", MB_OK | MB_ICONINFORMATION);
            return;
        }
    }

    int addedCount = 0;
    int skippedCount = 0;
    for (UINT fileIndex = 0; fileIndex < fileCount; fileIndex++) {
        wchar_t filePath[MenuPathCapacity];
        filePath[0] = L'\0';
        UINT length = DragQueryFileW(drop, fileIndex, filePath, ARRAYSIZE(filePath));
        if (length == 0 || length >= ARRAYSIZE(filePath)) {
            skippedCount++;
            continue;
        }
        wchar_t shortcutName[MenuNameCapacity];
        BuildShortcutNameFromPath(filePath, shortcutName, ARRAYSIZE(shortcutName));
        if (shortcutName[0] == L'\0') {
            shortcutName[0] = L'?';
            shortcutName[1] = L'\0';
        }
        // 拖入的快捷方式（.lnk/.url）解析为实际目标路径保存，避免原快捷方式被删除后失效
        wchar_t commandPath[MenuPathCapacity];
        ResolveShortcutPath(filePath, commandPath, ARRAYSIZE(commandPath));
        if (!MenuStoreAddShortcut(&state->Menu, categoryIndex, shortcutName, commandPath)) {
            skippedCount++;
            continue;
        }
        addedCount++;
        LoggerInfo(L"拖入创建快捷方式：%ls（菜单：%ls，命令：%ls）",
            shortcutName, state->Menu.Categories[categoryIndex].Name, commandPath);
    }

    if (addedCount == 0) {
        if (skippedCount > 0) {
            MessageBoxW(state->Window, L"无法添加快捷方式（可能该菜单的快捷方式数量已达上限）。",
                L"拖入创建快捷方式", MB_OK | MB_ICONINFORMATION);
        }
        return;
    }

    // 显示目标菜单（未展开时展开）
    if (!state->CategoryViews[categoryIndex].Expanded) {
        ToggleCategoryExpand(state, categoryIndex);
    }
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    ClampMenuScroll(state);
    SaveMenuConfig(state);
    InvalidateRect(state->Window, NULL, TRUE);
    if (skippedCount > 0) {
        MessageBoxW(state->Window, L"部分文件未添加（快捷方式数量已达上限）。", L"拖入创建快捷方式", MB_OK | MB_ICONINFORMATION);
    }
    ScheduleHideIfNeeded(state);
}

// 双击一级菜单名称：重命名
static void HandleRenameCategory(WindowState* state, int categoryIndex)
{
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    wchar_t oldName[MenuNameCapacity];
    StringCchCopyW(oldName, ARRAYSIZE(oldName), state->Menu.Categories[categoryIndex].Name);

    wchar_t nameText[MenuNameCapacity];
    StringCchCopyW(nameText, ARRAYSIZE(nameText), oldName);
    wchar_t commandText[MenuPathCapacity] = L"";

    state->MenuOpen = TRUE;
    state->ModalDialogOpen = TRUE;
    KillTimer(state->Window, TimerIdHideDelay);
    BOOL accepted = MenuItemDialogShow(state->Instance, state->Window, L"重命名菜单", FALSE,
        nameText, ARRAYSIZE(nameText), commandText, ARRAYSIZE(commandText), NULL, 0, &state->Config);
    state->ModalDialogOpen = FALSE;
    state->MenuOpen = FALSE;
    if (!accepted) {
        ScheduleHideIfNeeded(state);
        return;
    }
    if (lstrcmpW(nameText, oldName) == 0) {
        ScheduleHideIfNeeded(state);
        return;
    }
    if (!MenuStoreSetCategoryName(&state->Menu, categoryIndex, nameText)) {
        MessageBoxW(state->Window, L"重命名失败：名称不能为空。", L"抽屉菜单", MB_OK | MB_ICONWARNING);
        ScheduleHideIfNeeded(state);
        return;
    }

    SaveMenuConfig(state);
    LoggerInfo(L"重命名菜单：“%ls”→“%ls”", oldName, state->Menu.Categories[categoryIndex].Name);
    state->HoverKind = HoverNone;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    InvalidateRect(state->Window, NULL, TRUE);
    ScheduleHideIfNeeded(state);
}

static void HandleClientLeftClick(WindowState* state, POINT point)
{
    MenuLayout layout;
    ComputeMenuLayout(state, &layout);

    if (PtInRect(&layout.AddButtonRect, point)) {
        HandleAddCategory(state);
        return;
    }

    RECT pinButton = GetTitlePinButtonRect(state);
    if (PtInRect(&pinButton, point)) {
        LoggerInfo(L"图钉按钮：%ls", state->Config.AutoHide ? L"锁定窗体（固定显示）" : L"取消锁定（恢复自动隐藏）");
        KillTimer(state->Window, TimerIdTooltip);
        state->TooltipVisible = FALSE;
        ToggleAutoHide(state);
        return;
    }

    // 垂直滚动条：拖动滑块 / 点击轨道翻页
    if (layout.MaxScroll > 0) {
        if (PtInRect(&layout.ScrollThumbRect, point)) {
            BeginScrollDrag(state, point.y);
            return;
        }
        if (PtInRect(&layout.ScrollTrackRect, point)) {
            if (point.y < layout.ScrollThumbRect.top) {
                ScrollMenuBy(state, -layout.PageScroll);
            } else if (point.y >= layout.ScrollThumbRect.bottom) {
                ScrollMenuBy(state, layout.PageScroll);
            }
            return;
        }
    }

    if (IsAnyCategoryAnimating(state)) {
        return;
    }

    for (int index = 0; index < layout.RowCount; index++) {
        const MenuRowLayout* row = &layout.Rows[index];
        if (!PtInRect(&row->Rect, point) || !PtInRect(&row->ClipRect, point)) {
            continue;
        }
        if (row->Kind == MenuRowAddShortcut) {
            HandleAddShortcut(state, row->CategoryIndex);
            return;
        }
        if (PtInRect(&row->DeleteRect, point)) {
            HandleRemoveMenuItem(state, row->CategoryIndex, row->ShortcutIndex);
            return;
        }
        if (row->Kind == MenuRowCategory) {
            // 分类标题：按下先记录，松开未拖动才展开/折叠；移动超过阈值则拖动调整顺序
            BeginCategoryPointer(state, row->CategoryIndex, point, &row->Rect);
        } else {
            // 快捷方式：按下时先不启动，松开且未拖动才启动；移动超过阈值则进入拖动排序
            BeginShortcutPointer(state, row->CategoryIndex, row->ShortcutIndex, point, &row->Rect);
        }
        return;
    }
}

// ---------------------------------------------------------------------------
// 停靠 / 右键菜单 / 托盘
// ---------------------------------------------------------------------------

static void SetDockEdge(WindowState* state, DockEdge edge)
{
    BOOL changed = state->Config.Edge != edge;
    BOOL wasHidden = !state->ShouldShow;
    state->DockMonitor = MonitorFromWindow(state->Window, MONITOR_DEFAULTTONEAREST);
    state->Config.Edge = edge;
    LoggerInfo(L"停靠边缘切换为：%ls", GetEdgeDisplayName(edge));
    if (changed) {
        SaveWindowConfig(state);
    }
    if (wasHidden) {
        // 隐藏状态下切换停靠边：先移到新边缘外侧，再从新边缘滑出
        KillTimer(state->Window, TimerIdEdgeMonitor);
        RECT hiddenRect = ComputePanelRect(state, FALSE);
        SetWindowRect(state->Window, &hiddenRect);
    }
    ApplyVisibility(state, TRUE, TRUE);
    InvalidateRect(state->Window, NULL, TRUE);
}

static void ToggleAutoHide(WindowState* state)
{
    state->Config.AutoHide = state->Config.AutoHide ? 0 : 1;
    LoggerInfo(L"自动隐藏已%ls", state->Config.AutoHide ? L"开启" : L"关闭");
    SaveWindowConfig(state);
    if (!state->Config.AutoHide) {
        ApplyVisibility(state, TRUE, TRUE);
    } else if (IsCursorInsideWindow(state->Window)) {
        ApplyVisibility(state, TRUE, TRUE);
    } else {
        ApplyVisibility(state, FALSE, TRUE);
    }
    InvalidateRect(state->Window, NULL, TRUE);
}

static void ApplyConfigFromSettings(WindowState* state, const AppConfig* newConfig)
{
    state->Config = *newConfig;
    ConfigClamp(&state->Config);
    UpdateThemePalette(state);
    if (state->ShouldShow) {
        state->DockMonitor = MonitorFromWindow(state->Window, MONITOR_DEFAULTTONEAREST);
    }
    LoggerInfo(L"设置已应用（界面风格=%ls，强调色=%06X，停靠=%ls，面板厚度=%d，自动隐藏=%ls，隐藏延迟=%d 毫秒，动画时长=%d 毫秒）",
        ConfigThemeToText(state->Config.Theme), (unsigned int)(state->Config.AccentColor & 0xFFFFFF),
        GetEdgeDisplayName(state->Config.Edge), state->Config.PanelSize,
        state->Config.AutoHide ? L"开启" : L"关闭", state->Config.HideDelayMs, state->Config.AnimationMs);
    SaveWindowConfig(state);
    ApplyVisibility(state, TRUE, TRUE);
    ClampMenuScroll(state);
    InvalidateRect(state->Window, NULL, TRUE);
}

static void OpenSettingsWindow(WindowState* state)
{
    // 打开设置窗体前重新读取配置文件，确保显示的是当前最新配置
    AppConfig edited = state->Config;
    wchar_t configFile[MAX_PATH];
    if (AppPathGetConfigFile(configFile, ARRAYSIZE(configFile))) {
        AppConfig diskConfig;
        ConfigLoadResult result = ConfigLoad(&diskConfig, configFile);
        if (result == ConfigLoadSuccess) {
            edited = diskConfig;
            LoggerInfo(L"设置窗体读取当前配置：%ls（界面风格=%ls，强调色=%06X，停靠=%ls，面板厚度=%d，自动隐藏=%ls，隐藏延迟=%d 毫秒，动画时长=%d 毫秒）",
                configFile, ConfigThemeToText(edited.Theme), (unsigned int)(edited.AccentColor & 0xFFFFFF),
                GetEdgeDisplayName(edited.Edge), edited.PanelSize,
                edited.AutoHide ? L"开启" : L"关闭", edited.HideDelayMs, edited.AnimationMs);
        } else if (result == ConfigLoadFailed) {
            LoggerError(L"设置窗体读取配置文件失败，保留原文件不覆盖，使用当前内存配置：%ls", configFile);
        }
    }
    state->MenuOpen = TRUE;
    state->ModalDialogOpen = TRUE;
    KillTimer(state->Window, TimerIdHideDelay);
    BOOL accepted = SettingsWindowShow(state->Instance, state->Window, &edited);
    state->ModalDialogOpen = FALSE;
    state->MenuOpen = FALSE;
    if (accepted) {
        ApplyConfigFromSettings(state, &edited);
    } else {
        ScheduleHideIfNeeded(state);
    }
}

// 选择图标文件（.ico 图标 / 程序 / 快捷方式 / 文件）
static BOOL PickMenuIconFile(HWND owner, wchar_t* pathBuffer, int capacity, const wchar_t* initialPath)
{
    wchar_t filePath[MenuPathCapacity];
    filePath[0] = L'\0';
    if (initialPath != NULL && initialPath[0] != L'\0') {
        StringCchCopyW(filePath, ARRAYSIZE(filePath), initialPath);
    }
    const wchar_t* filter = L"图标与程序 (*.ico;*.exe;*.dll;*.lnk;*.cpl;*.scr)\0*.ico;*.exe;*.dll;*.lnk;*.cpl;*.scr\0所有文件 (*.*)\0*.*\0";

    OPENFILENAMEW openFile = { 0 };
    openFile.lStructSize = sizeof(openFile);
    openFile.hwndOwner = owner;
    openFile.lpstrFilter = filter;
    openFile.nFilterIndex = 1;
    openFile.lpstrFile = filePath;
    openFile.nMaxFile = ARRAYSIZE(filePath);
    openFile.lpstrTitle = L"选择菜单图标";
    openFile.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;

    if (!GetOpenFileNameW(&openFile)) {
        return FALSE;
    }
    StringCchCopyW(pathBuffer, (size_t)capacity, filePath);
    return TRUE;
}

static void HandleSetCategoryIcon(WindowState* state, int categoryIndex)
{
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    wchar_t chosenPath[MenuPathCapacity];
    chosenPath[0] = L'\0';
    state->MenuOpen = TRUE;
    state->ModalDialogOpen = TRUE;
    KillTimer(state->Window, TimerIdHideDelay);
    BOOL picked = PickMenuIconFile(state->Window, chosenPath, ARRAYSIZE(chosenPath),
        state->Menu.Categories[categoryIndex].IconPath);
    state->ModalDialogOpen = FALSE;
    state->MenuOpen = FALSE;
    if (picked) {
        wchar_t oldIconPath[MenuPathCapacity];
        StringCchCopyW(oldIconPath, ARRAYSIZE(oldIconPath), state->Menu.Categories[categoryIndex].IconPath);
        MenuStoreSetCategoryIcon(&state->Menu, categoryIndex, chosenPath);
        RemoveCategoryIconCacheEntry(state, oldIconPath);
        RemoveCategoryIconCacheEntry(state, chosenPath);
        SaveMenuConfig(state);
        LoggerInfo(L"设置菜单“%ls”图标：%ls", state->Menu.Categories[categoryIndex].Name, chosenPath);
        InvalidateRect(state->Window, NULL, TRUE);
    }
    ScheduleHideIfNeeded(state);
}

static void HandleClearCategoryIcon(WindowState* state, int categoryIndex)
{
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    wchar_t oldIconPath[MenuPathCapacity];
    StringCchCopyW(oldIconPath, ARRAYSIZE(oldIconPath), state->Menu.Categories[categoryIndex].IconPath);
    MenuStoreSetCategoryIcon(&state->Menu, categoryIndex, L"");
    RemoveCategoryIconCacheEntry(state, oldIconPath);
    SaveMenuConfig(state);
    LoggerInfo(L"恢复菜单“%ls”默认首字图标", state->Menu.Categories[categoryIndex].Name);
    InvalidateRect(state->Window, NULL, TRUE);
}

static void HandleMenuCommand(WindowState* state, int command)
{
    switch (command) {
    case MenuCommandDockLeft:
        SetDockEdge(state, DockEdgeLeft);
        break;
    case MenuCommandDockRight:
        SetDockEdge(state, DockEdgeRight);
        break;
    case MenuCommandDockTop:
        SetDockEdge(state, DockEdgeTop);
        break;
    case MenuCommandDockBottom:
        SetDockEdge(state, DockEdgeBottom);
        break;
    case MenuCommandToggleAutoHide:
        ToggleAutoHide(state);
        break;
    case MenuCommandSettings:
        OpenSettingsWindow(state);
        break;
    case MenuCommandSetCategoryIcon:
        HandleSetCategoryIcon(state, state->ContextCategoryIndex);
        break;
    case MenuCommandClearCategoryIcon:
        HandleClearCategoryIcon(state, state->ContextCategoryIndex);
        break;
    case MenuCommandExit:
        LoggerInfo(L"用户选择退出");
        DestroyWindow(state->Window);
        break;
    default:
        break;
    }
}

static void ShowContextMenu(WindowState* state)
{
    if (state->Window == NULL || state->ModalDialogOpen) {
        return;
    }
    POINT cursor;
    GetCursorPos(&cursor);

    HMENU menu = CreatePopupMenu();
    HMENU dockMenu = CreatePopupMenu();
    if (menu == NULL || dockMenu == NULL) {
        if (dockMenu != NULL) {
            DestroyMenu(dockMenu);
        }
        if (menu != NULL) {
            DestroyMenu(menu);
        }
        return;
    }

    AppendMenuW(dockMenu, MF_STRING | (state->Config.Edge == DockEdgeLeft ? MF_CHECKED : 0), MenuCommandDockLeft, L"左侧边缘");
    AppendMenuW(dockMenu, MF_STRING | (state->Config.Edge == DockEdgeRight ? MF_CHECKED : 0), MenuCommandDockRight, L"右侧边缘");
    AppendMenuW(dockMenu, MF_STRING | (state->Config.Edge == DockEdgeTop ? MF_CHECKED : 0), MenuCommandDockTop, L"顶部边缘");
    AppendMenuW(dockMenu, MF_STRING | (state->Config.Edge == DockEdgeBottom ? MF_CHECKED : 0), MenuCommandDockBottom, L"底部边缘");

    // 判断右键位置是否落在某个一级菜单行上，是则提供该菜单的图标设置
    int contextCategory = -1;
    POINT clientPoint = cursor;
    ScreenToClient(state->Window, &clientPoint);
    if (state->ShouldShow && IsWindowVisible(state->Window)) {
        MenuLayout layout;
        ComputeMenuLayout(state, &layout);
        for (int index = 0; index < layout.RowCount; index++) {
            const MenuRowLayout* row = &layout.Rows[index];
            if (row->Kind == MenuRowCategory && PtInRect(&row->Rect, clientPoint) &&
                PtInRect(&row->ClipRect, clientPoint)) {
                contextCategory = row->CategoryIndex;
                break;
            }
        }
    }
    state->ContextCategoryIndex = contextCategory;
    if (contextCategory >= 0 && contextCategory < state->Menu.CategoryCount) {
        AppendMenuW(menu, MF_STRING, MenuCommandSetCategoryIcon, L"设置菜单图标...");
        if (state->Menu.Categories[contextCategory].IconPath[0] != L'\0') {
            AppendMenuW(menu, MF_STRING, MenuCommandClearCategoryIcon, L"恢复默认菜单图标");
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    }

    AppendMenuW(menu, MF_POPUP, (UINT_PTR)dockMenu, L"停靠位置");
    AppendMenuW(menu, MF_STRING | (state->Config.AutoHide ? MF_CHECKED : 0), MenuCommandToggleAutoHide, L"自动隐藏");
    AppendMenuW(menu, MF_STRING, MenuCommandSettings, L"设置...");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, MenuCommandExit, L"退出");

    state->MenuOpen = TRUE;
    KillTimer(state->Window, TimerIdHideDelay);
    SetForegroundWindow(state->Window);
    int command = (int)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        cursor.x, cursor.y, state->Window, NULL);
    PostMessageW(state->Window, WM_NULL, 0, 0);
    state->MenuOpen = FALSE;
    DestroyMenu(menu);

    if (command != 0) {
        HandleMenuCommand(state, command);
    }
}

static BOOL AddTrayIcon(WindowState* state)
{
    if (state->TrayAdded) {
        return TRUE;
    }
    NOTIFYICONDATAW data = { 0 };
    data.cbSize = sizeof(data);
    data.hWnd = state->Window;
    data.uID = TrayIconId;
    data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    data.uCallbackMessage = TrayCallbackMessage;
    data.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    StringCchCopyW(data.szTip, ARRAYSIZE(data.szTip), L"LiuyTools 抽屉菜单");
    state->TrayData = data;
    state->TrayAdded = Shell_NotifyIconW(NIM_ADD, &data) ? TRUE : FALSE;
    return state->TrayAdded;
}

static void RemoveTrayIcon(WindowState* state)
{
    if (state->TrayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &state->TrayData);
        state->TrayAdded = FALSE;
    }
}

static void HandleTrayClick(WindowState* state, UINT eventMessage)
{
    if (state->ModalDialogOpen) {
        return;
    }
    if (eventMessage == WM_LBUTTONUP) {
        if (state->ShouldShow) {
            ApplyVisibility(state, FALSE, TRUE);
        } else {
            ApplyVisibility(state, TRUE, TRUE);
            KillTimer(state->Window, TimerIdHideDelay); // 由托盘呼出时先保持显示，等待鼠标移入后再按离开规则收起
        }
    } else if (eventMessage == WM_RBUTTONUP || eventMessage == WM_CONTEXTMENU) {
        ShowContextMenu(state);
    }
}

// 拖动结束后吸附到最近的屏幕边缘
static void SnapToEdge(WindowState* state)
{
    RECT windowRect;
    GetWindowRect(state->Window, &windowRect);

    // 以拖动落下位置所在的显示器作为新的停靠目标显示器
    state->DockMonitor = MonitorFromWindow(state->Window, MONITOR_DEFAULTTONEAREST);
    RECT work = GetTargetWorkArea(state);
    long distanceLeft = labs(windowRect.left - work.left);
    long distanceRight = labs(work.right - windowRect.right);
    long distanceTop = labs(windowRect.top - work.top);
    long distanceBottom = labs(work.bottom - windowRect.bottom);

    DockEdge edge = DockEdgeRight;
    long best = distanceRight;
    if (distanceLeft < best) {
        best = distanceLeft;
        edge = DockEdgeLeft;
    }
    if (distanceTop < best) {
        best = distanceTop;
        edge = DockEdgeTop;
    }
    if (distanceBottom < best) {
        best = distanceBottom;
        edge = DockEdgeBottom;
    }

    BOOL changed = state->Config.Edge != edge;
    state->Config.Edge = edge;
    LoggerInfo(L"窗体拖动结束，吸附到%ls", GetEdgeDisplayName(edge));
    if (changed) {
        SaveWindowConfig(state);
    }
    ApplyVisibility(state, TRUE, TRUE);
    InvalidateRect(state->Window, NULL, TRUE);
}

// ---------------------------------------------------------------------------
// 绘制
// ---------------------------------------------------------------------------

// 获取一级菜单自定义图标（带缓存）；未设置或加载失败返回 NULL，使用首字图标。
// 首次遇到未缓存的路径时只登记后台加载请求，当前帧先显示首字图标，完成后自动刷新。
static HICON GetCategoryIcon(WindowState* state, const wchar_t* iconPath)
{
    if (iconPath == NULL || iconPath[0] == L'\0') {
        return NULL;
    }
    int iconSize = ScaleValue(state, BaseMenuRowHeight - BaseMenuIconInset * 2);
    if (iconSize < 16) {
        iconSize = 16;
    }
    UINT hash = HashIconKey(iconPath);
    for (int index = 0; index < state->CategoryIconCacheCount; index++) {
        ShortcutIconCacheEntry* entry = &state->CategoryIconCache[index];
        if (entry->Hash == hash && wcscmp(entry->Command, iconPath) == 0) {
            entry->LastUseTick = GetTickCount64();
            if (entry->Size != iconSize) {
                // DPI 变化后按新尺寸重新提取，保证图标清晰
                if (entry->Icon != NULL) {
                    DestroyIcon(entry->Icon);
                    entry->Icon = NULL;
                }
                entry->Ready = FALSE;
                entry->Size = iconSize;
                RequestIconLoad(IconLoadCategory, iconPath, iconSize);
                return NULL;
            }
            return entry->Ready ? entry->Icon : NULL;
        }
    }

    ShortcutIconCacheEntry* entry = AllocateIconCacheEntry(state->CategoryIconCache,
        &state->CategoryIconCacheCount, CategoryIconCacheSize, GetTickCount64());
    StringCchCopyW(entry->Command, ARRAYSIZE(entry->Command), iconPath);
    entry->Hash = hash;
    entry->Size = iconSize;
    entry->Ready = FALSE;
    entry->Icon = NULL;
    RequestIconLoad(IconLoadCategory, iconPath, iconSize);
    return NULL;
}

// 绘制单行界面文字：优先使用 DirectWrite（ClearType 渲染、字重层次与现代字体），
// 初始化失败时回退到 GDI DrawTextW。align 为 UiTextAlign*，垂直方向始终居中。
static void DrawMenuText(const WindowState* state, HDC dc, HFONT fallbackFont, const RECT* rect,
    const wchar_t* text, int face, COLORREF color, int align)
{
    if (dc == NULL || rect == NULL || text == NULL || text[0] == L'\0') {
        return;
    }
    if (state->TextRendererReady && UiTextDraw(dc, rect, text, face, color, align)) {
        return;
    }
    RECT fallbackRect = *rect;
    SelectObject(dc, fallbackFont);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    UINT flags = DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
    flags |= align == UiTextAlignCenter ? DT_CENTER : (align == UiTextAlignRight ? DT_RIGHT : DT_LEFT);
    DrawTextW(dc, text, -1, &fallbackRect, flags);
}

static RECT PaintRowIcon(WindowState* state, HDC dc, const RECT* row, const wchar_t* name, int cornerLogical,
    const wchar_t* iconPath)
{
    int inset = ScaleValue(state, BaseMenuIconInset);
    int iconSize = (row->bottom - row->top) - inset * 2;
    if (iconSize < 1) {
        iconSize = 1;
    }
    RECT iconRect;
    iconRect.left = row->left + inset;
    iconRect.top = row->top + inset;
    iconRect.right = iconRect.left + iconSize;
    iconRect.bottom = iconRect.top + iconSize;

    HICON customIcon = GetCategoryIcon(state, iconPath);
    if (customIcon != NULL) {
        DrawIconEx(dc, iconRect.left, iconRect.top, customIcon,
            iconRect.right - iconRect.left, iconRect.bottom - iconRect.top, 0, NULL, DI_NORMAL);
        return iconRect;
    }

    HBRUSH iconBrush = CreateSolidBrush(state->Palette.IconBackground);
    HGDIOBJ iconPen = SelectObject(dc, GetStockObject(NULL_PEN));
    HGDIOBJ iconOldBrush = SelectObject(dc, iconBrush);
    int iconCorner = ScaleValue(state, cornerLogical);
    RoundRect(dc, iconRect.left, iconRect.top, iconRect.right, iconRect.bottom, iconCorner, iconCorner);
    SelectObject(dc, iconOldBrush);
    SelectObject(dc, iconPen);
    DeleteObject(iconBrush);

    wchar_t firstCharacter[2] = { name[0], L'\0' };
    DrawMenuText(state, dc, state->TitleFont, &iconRect, firstCharacter,
        UiTextFaceTitle, state->Palette.AccentText, UiTextAlignCenter);
    return iconRect;
}

// 卡片式背景：圆角 + 细描边，可指定填充与描边颜色
static void PaintCardColors(const WindowState* state, HDC dc, const RECT* rect,
    COLORREF background, COLORREF border)
{
    int diameter = ScaleValue(state, state->Palette.CornerRadius) * 2;
    int borderWidth = ScaleValue(state, 1);
    if (borderWidth < 1) {
        borderWidth = 1;
    }
    HBRUSH brush = CreateSolidBrush(background);
    HPEN pen = CreatePen(PS_SOLID, borderWidth, border);
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, rect->left, rect->top, rect->right, rect->bottom, diameter, diameter);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(pen);
    DeleteObject(brush);
}

// 卡片式背景：圆角 + 细描边，悬停时变为高亮色
static void PaintCard(const WindowState* state, HDC dc, const RECT* rect, BOOL hovered)
{
    const ThemePalette* palette = &state->Palette;
    PaintCardColors(state, dc, rect,
        hovered ? palette->CardHoverBackground : palette->CardBackground,
        hovered ? palette->CardHoverBorder : palette->CardBorder);
}

// 删除按钮：悬停时显示与菜单行等高的长方形浅红底 + 红色 ×
static void PaintDeleteButton(const WindowState* state, HDC dc, HFONT font, const RECT* deleteRect,
    BOOL deleteHovered, int corner, int inset)
{
    (void)corner;
    (void)inset;
    int rectWidth = deleteRect->right - deleteRect->left;
    int rectHeight = deleteRect->bottom - deleteRect->top;
    int buttonWidth = ScaleValue(state, 34);
    if (buttonWidth > rectWidth) {
        buttonWidth = rectWidth;
    }
    if (buttonWidth < 1) {
        buttonWidth = 1;
    }
    RECT buttonRect;
    buttonRect.left = (deleteRect->left + deleteRect->right - buttonWidth) / 2;
    buttonRect.right = buttonRect.left + buttonWidth;
    buttonRect.top = deleteRect->top;
    buttonRect.bottom = deleteRect->top + rectHeight;

    if (deleteHovered) {
        FillColorRect(dc, buttonRect.left, buttonRect.top, buttonRect.right, buttonRect.bottom,
            state->Palette.DeleteHoverBackground);
    }
    DrawMenuText(state, dc, font, &buttonRect, L"×", UiTextFaceBody,
        deleteHovered ? state->Palette.DeleteHoverText : state->Palette.DeleteText, UiTextAlignCenter);
}

// 折叠箭头：折叠时朝右 “›”，展开时朝下 “⌄”
static void PaintChevronArrow(HDC dc, const RECT* rect, BOOL expanded, int size, int thickness, COLORREF color)
{
    int centerX = (rect->left + rect->right) / 2;
    int centerY = (rect->top + rect->bottom) / 2;
    POINT points[3];
    if (expanded) {
        points[0].x = centerX - size;
        points[0].y = centerY - size / 2;
        points[1].x = centerX;
        points[1].y = centerY + size / 2;
        points[2].x = centerX + size;
        points[2].y = centerY - size / 2;
    } else {
        points[0].x = centerX - size / 2;
        points[0].y = centerY - size;
        points[1].x = centerX + size / 2;
        points[1].y = centerY;
        points[2].x = centerX - size / 2;
        points[2].y = centerY + size;
    }
    HPEN pen = CreatePen(PS_SOLID, thickness, color);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    Polyline(dc, points, 3);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

static void PaintCategoryRow(WindowState* state, HDC dc, const MenuRowLayout* row)
{
    int categoryIndex = row->CategoryIndex;
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    const wchar_t* nameText = state->Menu.Categories[categoryIndex].Name;
    const wchar_t* iconPath = state->Menu.Categories[categoryIndex].IconPath;
    const CategoryViewState* view = &state->CategoryViews[categoryIndex];
    int corner = ScaleValue(state, state->Palette.CornerRadius <= 2 ? 4 : state->Palette.CornerRadius * 2);
    BOOL itemHovered = state->HoverKind == HoverMenuItem && state->HoverCategory == categoryIndex &&
        state->HoverShortcut < 0;
    BOOL deleteHovered = state->HoverKind == HoverDeleteButton && state->HoverCategory == categoryIndex &&
        state->HoverShortcut < 0;
    BOOL pressed = state->PointerDownActive && state->PointerDownIsCategory &&
        state->PointerCategory == categoryIndex;
    BOOL dragSource = state->CategoryDragActive && state->CategoryDragIndex == categoryIndex;

    const ThemePalette* palette = &state->Palette;
    if (dragSource) {
        // 拖动中的分类标题：淡色空占位
        PaintCardColors(state, dc, &row->Rect,
            MixColor(palette->CardBackground, palette->WindowBackground, 0.65),
            MixColor(palette->CardBorder, palette->WindowBackground, 0.45));
        return;
    }
    if (pressed) {
        PaintCardColors(state, dc, &row->Rect,
            MixColor(palette->CardHoverBackground, palette->AccentText, 0.12),
            MixColor(palette->CardHoverBorder, palette->AccentText, 0.40));
    } else {
        PaintCard(state, dc, &row->Rect, itemHovered);
    }

    RECT iconRect = PaintRowIcon(state, dc, &row->Rect, nameText, 7, iconPath);

    int textLeft = iconRect.right + ScaleValue(state, 10);
    int textRight = row->DeleteRect.left - ScaleValue(state, 4);
    if (textRight > textLeft) {
        RECT nameRect = { textLeft, row->Rect.top, textRight, row->Rect.bottom };
        DrawMenuText(state, dc, state->CategoryFont, &nameRect, nameText, UiTextFaceCategory,
            view->Expanded ? state->Palette.AccentText : state->Palette.InfoText, UiTextAlignLeft);
    }

    int arrowSize = ScaleValue(state, 5);
    int arrowThickness = ScaleValue(state, 2);
    if (arrowThickness < 1) {
        arrowThickness = 1;
    }
    PaintChevronArrow(dc, &row->ChevronRect, view->Expanded, arrowSize, arrowThickness,
        view->Expanded ? state->Palette.AccentText : state->Palette.ChevronText);

    if (itemHovered || deleteHovered) {
        PaintDeleteButton(state, dc, state->BodyFont, &row->DeleteRect, deleteHovered, corner, ScaleValue(state, 6));
    }
}

// 图标下方名称：最多显示 6 个字，超出时显示前 5 个字 + “…”
static void FormatShortcutName(const wchar_t* name, wchar_t* buffer, int capacity)
{
    if (buffer == NULL || capacity <= 0) {
        return;
    }
    buffer[0] = L'\0';
    if (name == NULL || name[0] == L'\0') {
        return;
    }

    int length = lstrlenW(name);
    if (length <= BaseShortcutNameChars) {
        StringCchCopyW(buffer, (size_t)capacity, name);
        return;
    }

    int outputLength = 0;
    int index = 0;
    int charCount = 0;
    while (name[index] != L'\0' && charCount < BaseShortcutNameChars - 1) {
        int step = 1;
        if (name[index] >= 0xD800 && name[index] <= 0xDBFF &&
            name[index + 1] >= 0xDC00 && name[index + 1] <= 0xDFFF) {
            step = 2; // 不拆分代理对
        }
        if (outputLength + step + 1 >= capacity) {
            break;
        }
        for (int offset = 0; offset < step; offset++) {
            buffer[outputLength++] = name[index + offset];
        }
        index += step;
        charCount++;
    }
    buffer[outputLength++] = L'…';
    buffer[outputLength] = L'\0';
}

// 获取快捷方式对应的程序/文件图标（带缓存）；网址或取不到图标时返回 NULL，使用首字图标。
// 首次遇到未缓存的命令时只登记后台加载请求，当前帧先显示首字图标，完成后自动刷新。
static HICON GetShortcutIcon(WindowState* state, const wchar_t* command)
{
    if (command == NULL || command[0] == L'\0') {
        return NULL;
    }
    if (wcsstr(command, L"://") != NULL) {
        return NULL;
    }
    int iconSize = ScaleValue(state, BaseShortcutIconSize);
    if (iconSize < 16) {
        iconSize = 16;
    }

    UINT hash = HashIconKey(command);
    for (int index = 0; index < state->IconCacheCount; index++) {
        ShortcutIconCacheEntry* entry = &state->IconCache[index];
        if (entry->Hash == hash && wcscmp(entry->Command, command) == 0) {
            entry->LastUseTick = GetTickCount64();
            if (entry->Size != iconSize) {
                // DPI 变化后按新尺寸重新提取，保证图标清晰
                if (entry->Icon != NULL) {
                    DestroyIcon(entry->Icon);
                    entry->Icon = NULL;
                }
                entry->Ready = FALSE;
                entry->Size = iconSize;
                RequestIconLoad(IconLoadShortcut, command, iconSize);
                return NULL;
            }
            return entry->Ready ? entry->Icon : NULL;
        }
    }

    ShortcutIconCacheEntry* entry = AllocateIconCacheEntry(state->IconCache,
        &state->IconCacheCount, MenuIconCacheSize, GetTickCount64());
    StringCchCopyW(entry->Command, ARRAYSIZE(entry->Command), command);
    entry->Hash = hash;
    entry->Size = iconSize;
    entry->Ready = FALSE;
    entry->Icon = NULL;
    RequestIconLoad(IconLoadShortcut, command, iconSize);
    return NULL;
}

// 绘制图标：有真实程序图标时画图标，否则画圆角首字徽标
static void PaintTileIcon(WindowState* state, HDC dc, const RECT* tile, const wchar_t* name, HICON icon)
{
    int displaySize = ScaleValue(state, BaseShortcutIconSize);
    RECT iconRect;
    iconRect.left = tile->left + ((tile->right - tile->left) - displaySize) / 2;
    iconRect.top = tile->top + ScaleValue(state, 8);
    iconRect.right = iconRect.left + displaySize;
    iconRect.bottom = iconRect.top + displaySize;

    if (icon != NULL) {
        DrawIconEx(dc, iconRect.left, iconRect.top, icon, displaySize, displaySize, 0, NULL, DI_NORMAL);
        return;
    }

    HBRUSH iconBrush = CreateSolidBrush(state->Palette.IconBackground);
    HGDIOBJ iconPen = SelectObject(dc, GetStockObject(NULL_PEN));
    HGDIOBJ iconOldBrush = SelectObject(dc, iconBrush);
    int iconCorner = ScaleValue(state, 8);
    RoundRect(dc, iconRect.left, iconRect.top, iconRect.right, iconRect.bottom, iconCorner, iconCorner);
    SelectObject(dc, iconOldBrush);
    SelectObject(dc, iconPen);
    DeleteObject(iconBrush);

    wchar_t firstCharacter[2] = { name[0], L'\0' };
    DrawMenuText(state, dc, state->TitleFont, &iconRect, firstCharacter,
        UiTextFaceTitle, state->Palette.AccentText, UiTextAlignCenter);
}

// 二级快捷方式：只显示图标 + 图标下方程序名称（最多 6 个字）
static void PaintShortcutRow(WindowState* state, HDC dc, const MenuRowLayout* row)
{
    int categoryIndex = row->CategoryIndex;
    int shortcutIndex = row->ShortcutIndex;
    if (categoryIndex < 0 || categoryIndex >= state->Menu.CategoryCount) {
        return;
    }
    const MenuCategory* category = &state->Menu.Categories[categoryIndex];
    if (shortcutIndex < 0 || shortcutIndex >= category->ShortcutCount) {
        return;
    }
    const ShortcutItem* shortcut = &category->Shortcuts[shortcutIndex];
    BOOL itemHovered = state->HoverKind == HoverMenuItem && state->HoverCategory == categoryIndex &&
        state->HoverShortcut == shortcutIndex;
    BOOL deleteHovered = state->HoverKind == HoverDeleteButton && state->HoverCategory == categoryIndex &&
        state->HoverShortcut == shortcutIndex;
    // 按下（尚未松开/拖动）：轻微下压 + 淡强调色底，给出即时的按压反馈
    BOOL pressed = state->PointerDownActive && state->PointerCategory == categoryIndex &&
        state->PointerShortcut == shortcutIndex;
    BOOL launching = state->LaunchFeedbackActive && state->LaunchCategory == categoryIndex &&
        state->LaunchShortcut == shortcutIndex;
    // 拖动中的源图标：显示为淡色空占位，表示“已被拿起”
    BOOL dragSource = state->ShortcutDragActive && state->DragCategory == categoryIndex &&
        state->DragShortcut == shortcutIndex;

    const ThemePalette* palette = &state->Palette;
    if (dragSource) {
        PaintCardColors(state, dc, &row->Rect,
            MixColor(palette->CardBackground, palette->WindowBackground, 0.65),
            MixColor(palette->CardBorder, palette->WindowBackground, 0.45));
        return;
    }
    COLORREF cardBackground = itemHovered ? palette->CardHoverBackground : palette->CardBackground;
    COLORREF cardBorder = itemHovered ? palette->CardHoverBorder : palette->CardBorder;
    if (pressed) {
        cardBackground = MixColor(palette->CardHoverBackground, palette->AccentText, 0.12);
        cardBorder = MixColor(palette->CardHoverBorder, palette->AccentText, 0.40);
    } else if (launching) {
        // 启动反馈：用柔和的强调色底 + 细描边替代生硬粗描边，成功后短暂高亮表示已触发
        COLORREF launchAccent = state->LaunchStatusFailed ? palette->DeleteHoverText : palette->AccentText;
        cardBackground = MixColor(palette->CardBackground, launchAccent, 0.09);
        cardBorder = MixColor(palette->CardBorder, launchAccent, 0.45);
    }
    PaintCardColors(state, dc, &row->Rect, cardBackground, cardBorder);

    int pressOffset = pressed ? ScaleValue(state, 1) : 0;
    if (pressed && pressOffset < 1) {
        pressOffset = 1;
    }
    RECT contentRect = row->Rect;
    OffsetRect(&contentRect, 0, pressOffset);

    HICON icon = GetShortcutIcon(state, shortcut->Command);
    PaintTileIcon(state, dc, &contentRect, shortcut->Name, icon);

    int displaySize = ScaleValue(state, BaseShortcutIconSize);
    wchar_t labelText[32];
    FormatShortcutName(shortcut->Name, labelText, ARRAYSIZE(labelText));
    RECT nameRect;
    nameRect.left = row->Rect.left + ScaleValue(state, 2);
    nameRect.right = row->Rect.right - ScaleValue(state, 2);
    nameRect.top = row->Rect.top + ScaleValue(state, 8) + displaySize + ScaleValue(state, 4) + pressOffset;
    nameRect.bottom = row->Rect.bottom - ScaleValue(state, 4) + pressOffset;
    if (nameRect.right > nameRect.left && nameRect.bottom > nameRect.top) {
        DrawMenuText(state, dc, state->CommandFont, &nameRect, labelText, UiTextFaceCommand,
            launching ? state->Palette.AccentText : state->Palette.InfoText, UiTextAlignCenter);
    }

    // 图标右上角删除按钮：仅在悬停图标或删除按钮时显示；悬停删除时为浅红底红 ×
    if (itemHovered || deleteHovered) {
        int inset = ScaleValue(state, 2);
        RECT buttonRect;
        buttonRect.left = row->DeleteRect.left + inset;
        buttonRect.top = row->DeleteRect.top + inset;
        buttonRect.right = row->DeleteRect.right - inset;
        buttonRect.bottom = row->DeleteRect.bottom - inset;
        int deleteCorner = ScaleValue(state, 10);
        if (deleteHovered) {
            HBRUSH deleteBrush = CreateSolidBrush(state->Palette.DeleteHoverBackground);
            HGDIOBJ savedPen = SelectObject(dc, GetStockObject(NULL_PEN));
            HGDIOBJ savedBrush = SelectObject(dc, deleteBrush);
            RoundRect(dc, buttonRect.left, buttonRect.top, buttonRect.right, buttonRect.bottom, deleteCorner, deleteCorner);
            SelectObject(dc, savedBrush);
            SelectObject(dc, savedPen);
            DeleteObject(deleteBrush);
        }
        DrawMenuText(state, dc, state->BodyFont, &buttonRect, L"×", UiTextFaceBody,
            deleteHovered ? state->Palette.DeleteHoverText : state->Palette.DeleteText, UiTextAlignCenter);
    }
}

// 网格末尾的“添加快捷方式”图标
static void PaintAddShortcutRow(WindowState* state, HDC dc, const MenuRowLayout* row)
{
    BOOL hovered = state->HoverKind == HoverAddShortcut && state->HoverCategory == row->CategoryIndex;
    PaintCard(state, dc, &row->Rect, hovered);

    PaintTileIcon(state, dc, &row->Rect, L"＋", NULL);

    int displaySize = ScaleValue(state, BaseShortcutIconSize);
    RECT nameRect;
    nameRect.left = row->Rect.left + ScaleValue(state, 2);
    nameRect.right = row->Rect.right - ScaleValue(state, 2);
    nameRect.top = row->Rect.top + ScaleValue(state, 8) + displaySize + ScaleValue(state, 4);
    nameRect.bottom = row->Rect.bottom - ScaleValue(state, 4);
    if (nameRect.right > nameRect.left && nameRect.bottom > nameRect.top) {
        DrawMenuText(state, dc, state->CommandFont, &nameRect, L"添加快捷方式", UiTextFaceCommand,
            state->Palette.AccentText, UiTextAlignCenter);
    }
}

// ---------------------------------------------------------------------------
// 拖动幽灵浮窗（独立 WS_EX_LAYERED 窗口，逐像素透明 + 柔和投影）
// 鼠标移动时仅调用 UpdateLayeredWindow 移动浮窗，不重绘主窗体；画面由 DWM
// 合成，移动顺滑无延迟。
// ---------------------------------------------------------------------------

// 圆角矩形有向距离：内部为负、外部为正（用于抗锯齿边缘与阴影衰减）
static float RoundedRectDistance(float pointX, float pointY,
    float left, float top, float right, float bottom, float radius)
{
    float halfWidth = (right - left) * 0.5f;
    float halfHeight = (bottom - top) * 0.5f;
    float centerX = (left + right) * 0.5f;
    float centerY = (top + bottom) * 0.5f;
    float qx = fabsf(pointX - centerX) - (halfWidth - radius);
    float qy = fabsf(pointY - centerY) - (halfHeight - radius);
    float ax = qx > 0.0f ? qx : 0.0f;
    float ay = qy > 0.0f ? qy : 0.0f;
    float m = qx > qy ? qx : qy;
    if (m > 0.0f) {
        m = 0.0f;
    }
    return sqrtf(ax * ax + ay * ay) + m - radius;
}

static void RegisterDragGhostClass(void)
{
    static BOOL registered = FALSE;
    if (registered) {
        return;
    }
    WNDCLASSEXW ghostClass;
    ZeroMemory(&ghostClass, sizeof(ghostClass));
    ghostClass.cbSize = sizeof(ghostClass);
    ghostClass.lpfnWndProc = DefWindowProcW;
    ghostClass.hInstance = GetModuleHandleW(NULL);
    ghostClass.lpszClassName = L"LiuyToolsDragGhost";
    if (RegisterClassExW(&ghostClass) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
        registered = TRUE;
    }
}

static void DestroyDragGhost(WindowState* state)
{
    if (state->DragGhostWindow != NULL) {
        DestroyWindow(state->DragGhostWindow);
        state->DragGhostWindow = NULL;
    }
    if (state->DragGhostDc != NULL) {
        if (state->DragGhostOldBitmap != NULL) {
            SelectObject(state->DragGhostDc, state->DragGhostOldBitmap);
            state->DragGhostOldBitmap = NULL;
        }
        DeleteDC(state->DragGhostDc);
        state->DragGhostDc = NULL;
    }
    if (state->DragGhostBitmap != NULL) {
        DeleteObject(state->DragGhostBitmap);
        state->DragGhostBitmap = NULL;
    }
    state->DragGhostSize.cx = 0;
    state->DragGhostSize.cy = 0;
    state->DragGhostPadding = 0;
}

static void ComputeDragGhostPosition(const WindowState* state, POINT* destination)
{
    POINT cursorScreen = state->DragCursor;
    if (state->Window != NULL) {
        ClientToScreen(state->Window, &cursorScreen);
    }
    destination->x = cursorScreen.x - state->DragGrabOffset.x - state->DragGhostPadding;
    destination->y = cursorScreen.y - state->DragGrabOffset.y - state->DragGhostPadding;
}

// 拖动过程中移动幽灵：分层窗口内容不变，仅移动位置，不重新上传位图，开销极小
static void MoveDragGhost(WindowState* state)
{
    if (state->DragGhostWindow == NULL || state->DragGhostSize.cx <= 0 || state->DragGhostSize.cy <= 0) {
        return;
    }
    POINT destination;
    ComputeDragGhostPosition(state, &destination);
    SetWindowPos(state->DragGhostWindow, NULL, destination.x, destination.y, 0, 0,
        SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}

// 把拖动卡片一次性渲染到 32 位 DIB：白底卡片 + 图标/名称 + 圆角抗锯齿 + 柔和阴影（预乘 Alpha）
static BOOL CreateDragGhost(WindowState* state)
{
    DestroyDragGhost(state);
    if (state->Window == NULL) {
        return FALSE;
    }
    BOOL categoryDrag = state->CategoryDragActive;
    int sourceCategoryIndex = categoryDrag ? state->CategoryDragIndex : state->DragCategory;
    if (sourceCategoryIndex < 0 || sourceCategoryIndex >= state->Menu.CategoryCount) {
        return FALSE;
    }
    const MenuCategory* category = &state->Menu.Categories[sourceCategoryIndex];
    const ShortcutItem* shortcut = NULL;
    if (!categoryDrag) {
        if (state->DragShortcut < 0 || state->DragShortcut >= category->ShortcutCount) {
            return FALSE;
        }
        shortcut = &category->Shortcuts[state->DragShortcut];
    }
    int tileWidth = state->DragTileSize.cx;
    int tileHeight = state->DragTileSize.cy;
    if (tileWidth <= 0 || tileHeight <= 0) {
        return FALSE;
    }

    int dpi = (int)state->Dpi;
    if (dpi <= 0) {
        dpi = BaseDpi;
    }
    int padding = MulDiv(16, dpi, BaseDpi);
    if (padding < 8) {
        padding = 8;
    }
    float shadowOffset = (float)MulDiv(4, dpi, BaseDpi);
    if (shadowOffset < 2.0f) {
        shadowOffset = 2.0f;
    }
    float shadowBlur = (float)MulDiv(10, dpi, BaseDpi);
    if (shadowBlur < 4.0f) {
        shadowBlur = 4.0f;
    }
    float cornerRadius = (float)ScaleValue(state, state->Palette.CornerRadius <= 2 ? 4 : state->Palette.CornerRadius);
    if (cornerRadius < 2.0f) {
        cornerRadius = 2.0f;
    }
    int width = tileWidth + padding * 2;
    int height = tileHeight + padding * 2;

    HDC screenDc = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screenDc);
    if (screenDc != NULL) {
        ReleaseDC(NULL, screenDc);
    }
    if (dc == NULL) {
        return FALSE;
    }

    BITMAPINFO bitmapInfo;
    ZeroMemory(&bitmapInfo, sizeof(bitmapInfo));
    bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bitmapInfo.bmiHeader.biWidth = width;
    bitmapInfo.bmiHeader.biHeight = -height; // 自上而下
    bitmapInfo.bmiHeader.biPlanes = 1;
    bitmapInfo.bmiHeader.biBitCount = 32;
    bitmapInfo.bmiHeader.biCompression = BI_RGB;
    VOID* bits = NULL;
    HBITMAP bitmap = CreateDIBSection(dc, &bitmapInfo, DIB_RGB_COLORS, &bits, NULL, 0);
    if (bitmap == NULL || bits == NULL) {
        DeleteDC(dc);
        return FALSE;
    }
    HGDIOBJ oldBitmap = SelectObject(dc, bitmap);

    RECT tileRect = { padding, padding, padding + tileWidth, padding + tileHeight };

    // 先在卡片区域绘制不透明内容，再逐像素合成圆角、透明度与投影
    HBRUSH cardBrush = CreateSolidBrush(state->Palette.CardBackground);
    FillRect(dc, &tileRect, cardBrush);
    DeleteObject(cardBrush);

    if (categoryDrag) {
        // 分类标题行卡片：图标 + 名称
        RECT iconRect = PaintRowIcon(state, dc, &tileRect, category->Name, 7, category->IconPath);
        int textLeft = iconRect.right + ScaleValue(state, 10);
        int textRight = tileRect.right - ScaleValue(state, 16);
        if (textRight > textLeft) {
            RECT nameRect = { textLeft, tileRect.top, textRight, tileRect.bottom };
            DrawMenuText(state, dc, state->CategoryFont, &nameRect, category->Name, UiTextFaceCategory,
                state->Palette.InfoText, UiTextAlignLeft);
        }
    } else {
        HICON icon = GetShortcutIcon(state, shortcut->Command);
        PaintTileIcon(state, dc, &tileRect, shortcut->Name, icon);
        wchar_t labelText[32];
        FormatShortcutName(shortcut->Name, labelText, ARRAYSIZE(labelText));
        RECT nameRect;
        nameRect.left = tileRect.left + ScaleValue(state, 2);
        nameRect.right = tileRect.right - ScaleValue(state, 2);
        nameRect.top = tileRect.top + ScaleValue(state, 8) + ScaleValue(state, BaseShortcutIconSize) + ScaleValue(state, 4);
        nameRect.bottom = tileRect.bottom - ScaleValue(state, 4);
        if (nameRect.right > nameRect.left && nameRect.bottom > nameRect.top) {
            DrawMenuText(state, dc, state->CommandFont, &nameRect, labelText, UiTextFaceCommand,
                state->Palette.InfoText, UiTextAlignCenter);
        }
    }
    GdiFlush();

    const float cardAlpha = 0.97f;
    float borderWidth = (float)ScaleValue(state, 1);
    if (borderWidth < 1.0f) {
        borderWidth = 1.0f;
    }
    borderWidth += 0.5f;
    COLORREF borderColor = MixColor(state->Palette.CardBorder, state->Palette.AccentText, 0.35);
    float borderRed = (float)GetRValue(borderColor);
    float borderGreen = (float)GetGValue(borderColor);
    float borderBlue = (float)GetBValue(borderColor);
    float cardLeft = (float)tileRect.left;
    float cardTop = (float)tileRect.top;
    float cardRight = (float)tileRect.right;
    float cardBottom = (float)tileRect.bottom;
    UINT* pixels = (UINT*)bits;

    for (int y = 0; y < height; y++) {
        float pointY = (float)y + 0.5f;
        for (int x = 0; x < width; x++) {
            float pointX = (float)x + 0.5f;
            float distance = RoundedRectDistance(pointX, pointY, cardLeft, cardTop, cardRight, cardBottom, cornerRadius);
            float coverage = 0.5f - distance;
            if (coverage < 0.0f) {
                coverage = 0.0f;
            } else if (coverage > 1.0f) {
                coverage = 1.0f;
            }

            float shadowAlpha = 0.0f;
            float shadowDistance = RoundedRectDistance(pointX, pointY - shadowOffset,
                cardLeft, cardTop, cardRight, cardBottom, cornerRadius);
            if (shadowDistance > 0.0f) {
                float falloff = 1.0f - shadowDistance / shadowBlur;
                if (falloff > 0.0f) {
                    shadowAlpha = falloff * falloff * 0.42f;
                }
            }

            if (coverage <= 0.0f) {
                UINT alpha = (UINT)(shadowAlpha * 255.0f + 0.5f);
                pixels[y * width + x] = alpha << 24; // 投影为黑色，预乘后 RGB 为 0
                continue;
            }

            UINT color = pixels[y * width + x];
            float red = (float)((color >> 16) & 0xFF);
            float green = (float)((color >> 8) & 0xFF);
            float blue = (float)(color & 0xFF);
            if (distance > -borderWidth) {
                float borderBlend = 1.0f + distance / borderWidth; // 外缘 1 → 内缘 0
                if (borderBlend > 1.0f) {
                    borderBlend = 1.0f;
                }
                red = red * (1.0f - borderBlend) + borderRed * borderBlend;
                green = green * (1.0f - borderBlend) + borderGreen * borderBlend;
                blue = blue * (1.0f - borderBlend) + borderBlue * borderBlend;
            }

            float layerAlpha = coverage * cardAlpha;
            float outAlpha = layerAlpha + shadowAlpha * (1.0f - layerAlpha);
            float outRed = red * layerAlpha;
            float outGreen = green * layerAlpha;
            float outBlue = blue * layerAlpha;
            UINT alphaByte = (UINT)(outAlpha * 255.0f + 0.5f);
            UINT redByte = (UINT)(outRed + 0.5f);
            UINT greenByte = (UINT)(outGreen + 0.5f);
            UINT blueByte = (UINT)(outBlue + 0.5f);
            if (alphaByte > 255) alphaByte = 255;
            if (redByte > 255) redByte = 255;
            if (greenByte > 255) greenByte = 255;
            if (blueByte > 255) blueByte = 255;
            pixels[y * width + x] = (alphaByte << 24) | (redByte << 16) | (greenByte << 8) | blueByte;
        }
    }
    GdiFlush();

    state->DragGhostDc = dc;
    state->DragGhostBitmap = bitmap;
    state->DragGhostOldBitmap = oldBitmap;
    state->DragGhostSize.cx = width;
    state->DragGhostSize.cy = height;
    state->DragGhostPadding = padding;

    RegisterDragGhostClass();
    state->DragGhostWindow = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        L"LiuyToolsDragGhost", L"", WS_POPUP, 0, 0, width, height,
        state->Window, NULL, GetModuleHandleW(NULL), NULL);
    if (state->DragGhostWindow == NULL) {
        DestroyDragGhost(state);
        return FALSE;
    }
    POINT destination;
    ComputeDragGhostPosition(state, &destination);
    POINT source = { 0, 0 };
    SIZE size = state->DragGhostSize;
    BLENDFUNCTION blend = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(state->DragGhostWindow, NULL, &destination, &size,
        state->DragGhostDc, &source, 0, &blend, ULW_ALPHA);
    ShowWindow(state->DragGhostWindow, SW_SHOWNOACTIVATE);
    return TRUE;
}

// 分类拖动时插入指示线的纵坐标：放在目标分类标题行上方间隙，追加末尾时放在最后一行下方
static int ComputeCategoryDropIndicatorY(const WindowState* state, const MenuLayout* layout)
{
    if (!state->CategoryDragActive || !state->CategoryDragTargetValid) {
        return -1;
    }
    int count = state->Menu.CategoryCount;
    int gap = ScaleValue(state, BaseMenuRowGap);
    int insertBefore = state->CategoryDragInsertBefore;
    if (insertBefore >= 0 && insertBefore < count) {
        for (int index = 0; index < layout->RowCount; index++) {
            const MenuRowLayout* row = &layout->Rows[index];
            if (row->Kind == MenuRowCategory && row->CategoryIndex == insertBefore) {
                int y = row->Rect.top - gap / 2;
                if (y < layout->ListRect.top + 2) {
                    y = layout->ListRect.top + 2;
                }
                if (y > layout->ListRect.bottom - 2) {
                    y = layout->ListRect.bottom - 2;
                }
                return y;
            }
        }
    }
    int lastBottom = -1;
    for (int index = 0; index < layout->RowCount; index++) {
        const MenuRowLayout* row = &layout->Rows[index];
        if (row->CategoryIndex == count - 1 && row->Rect.bottom > lastBottom) {
            lastBottom = row->Rect.bottom;
        }
    }
    if (lastBottom < 0) {
        return -1;
    }
    int y = lastBottom + gap / 2;
    if (y > layout->ListRect.bottom - 2) {
        y = layout->ListRect.bottom - 2;
    }
    if (y < layout->ListRect.top + 2) {
        return -1;
    }
    return y;
}

// 分类拖动插入指示线：强调色短横条 + 两端圆点
static void PaintCategoryDropIndicator(const WindowState* state, HDC dc, const RECT* listRect, int lineY)
{
    int thickness = ScaleValue(state, 3);
    if (thickness < 3) {
        thickness = 3;
    }
    int inset = ScaleValue(state, 6);
    int left = listRect->left + inset;
    int right = listRect->right - inset;
    int top = lineY - thickness / 2;
    int bottom = top + thickness;
    if (top < listRect->top) {
        bottom += listRect->top - top;
        top = listRect->top;
    }
    if (bottom > listRect->bottom) {
        top -= bottom - listRect->bottom;
        bottom = listRect->bottom;
    }
    if (right <= left || bottom <= top) {
        return;
    }
    int dotRadius = ScaleValue(state, 4);
    if (dotRadius < 4) {
        dotRadius = 4;
    }
    int centerY = (top + bottom) / 2;
    HBRUSH brush = CreateSolidBrush(state->Palette.AccentText);
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    HGDIOBJ oldBrush = SelectObject(dc, brush);
    RoundRect(dc, left, top, right, bottom, thickness, thickness);
    Ellipse(dc, left - dotRadius, centerY - dotRadius, left + dotRadius, centerY + dotRadius);
    Ellipse(dc, right - dotRadius, centerY - dotRadius, right + dotRadius, centerY + dotRadius);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
}

// 拖动排序时的浮层：目标槽位高亮框 / 分类插入线 + 跟随鼠标的图标幽灵
static void PaintShortcutDragOverlay(WindowState* state, HDC dc, int width, int height, const MenuLayout* layout)
{
    if (!state->ShortcutDragActive && !state->CategoryDragActive) {
        return;
    }
    if (state->CategoryDragActive) {
        int lineY = ComputeCategoryDropIndicatorY(state, layout);
        if (lineY >= 0) {
            PaintCategoryDropIndicator(state, dc, &layout->ListRect, lineY);
        }
        return;
    }

    // 放置目标指示
    if (state->DragTargetValid) {
        int targetCategory = state->DragTargetCategory;
        int targetCount = (targetCategory >= 0 && targetCategory < state->Menu.CategoryCount)
            ? state->Menu.Categories[targetCategory].ShortcutCount : 0;
        for (int index = 0; index < layout->RowCount; index++) {
            const MenuRowLayout* row = &layout->Rows[index];
            BOOL match = FALSE;
            if (row->Kind == MenuRowCategory) {
                match = state->DragTargetOnHeader && row->CategoryIndex == targetCategory;
            } else if (row->Kind == MenuRowShortcut) {
                match = !state->DragTargetOnHeader && row->CategoryIndex == targetCategory &&
                    row->ShortcutIndex == state->DragTargetSlot;
            } else if (row->Kind == MenuRowAddShortcut) {
                match = !state->DragTargetOnHeader && row->CategoryIndex == targetCategory &&
                    state->DragTargetSlot >= targetCount;
            }
            if (!match) {
                continue;
            }
            int saved = SaveDC(dc);
            IntersectClipRect(dc, row->ClipRect.left, row->ClipRect.top, row->ClipRect.right, row->ClipRect.bottom);
            RECT indicator = row->Rect;
            if (row->Kind == MenuRowCategory) {
                indicator.right = row->DeleteRect.left; // 只框住图标与名称区域
            }
            PaintDropIndicator(state, dc, &indicator);
            RestoreDC(dc, saved);
            break;
        }
    }

    // 已使用独立的分层浮窗显示拖动幽灵时，不再在主窗体内重复绘制
    if (state->DragGhostWindow != NULL) {
        return;
    }

    // 跟随鼠标的被拖动图标（分层浮窗不可用时的回退绘制）
    if (state->DragCategory < 0 || state->DragCategory >= state->Menu.CategoryCount) {
        return;
    }
    const MenuCategory* category = &state->Menu.Categories[state->DragCategory];
    if (state->DragShortcut < 0 || state->DragShortcut >= category->ShortcutCount) {
        return;
    }
    const ShortcutItem* shortcut = &category->Shortcuts[state->DragShortcut];
    int tileWidth = state->DragTileSize.cx;
    int tileHeight = state->DragTileSize.cy;
    if (tileWidth <= 0 || tileHeight <= 0) {
        return;
    }
    int titleHeight = ScaleValue(state, BaseTitleBarHeight);
    RECT ghost;
    ghost.left = state->DragCursor.x - state->DragGrabOffset.x;
    ghost.top = state->DragCursor.y - state->DragGrabOffset.y;
    if (ghost.left < 0) {
        ghost.left = 0;
    }
    if (ghost.left + tileWidth > width) {
        ghost.left = width - tileWidth;
    }
    if (ghost.top < titleHeight) {
        ghost.top = titleHeight;
    }
    if (ghost.top + tileHeight > height) {
        ghost.top = height - tileHeight;
    }
    if (ghost.left < 0 || ghost.top < titleHeight) {
        return;
    }
    ghost.right = ghost.left + tileWidth;
    ghost.bottom = ghost.top + tileHeight;

    const ThemePalette* palette = &state->Palette;
    int diameter = ScaleValue(state, palette->CornerRadius <= 2 ? 4 : palette->CornerRadius * 2);
    int shadowOffset = ScaleValue(state, 3);
    if (shadowOffset < 2) {
        shadowOffset = 2;
    }

    // 阴影
    HBRUSH shadowBrush = CreateSolidBrush(MixColor(palette->WindowBackground, RGB(0, 0, 0), 0.72));
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    HGDIOBJ oldBrush = SelectObject(dc, shadowBrush);
    RoundRect(dc, ghost.left + shadowOffset, ghost.top + shadowOffset,
        ghost.right + shadowOffset, ghost.bottom + shadowOffset, diameter, diameter);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(shadowBrush);

    // 卡片本体（强调色描边）
    int penWidth = ScaleValue(state, BaseDragIndicatorPen);
    if (penWidth < 2) {
        penWidth = 2;
    }
    HBRUSH cardBrush = CreateSolidBrush(palette->CardHoverBackground);
    HPEN cardPen = CreatePen(PS_SOLID, penWidth, palette->AccentText);
    oldBrush = SelectObject(dc, cardBrush);
    oldPen = SelectObject(dc, cardPen);
    RoundRect(dc, ghost.left, ghost.top, ghost.right, ghost.bottom, diameter, diameter);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    DeleteObject(cardPen);
    DeleteObject(cardBrush);

    int saved = SaveDC(dc);
    IntersectClipRect(dc, ghost.left, ghost.top, ghost.right, ghost.bottom);
    HICON icon = GetShortcutIcon(state, shortcut->Command);
    PaintTileIcon(state, dc, &ghost, shortcut->Name, icon);
    wchar_t labelText[32];
    FormatShortcutName(shortcut->Name, labelText, ARRAYSIZE(labelText));
    RECT nameRect;
    nameRect.left = ghost.left + ScaleValue(state, 2);
    nameRect.right = ghost.right - ScaleValue(state, 2);
    nameRect.top = ghost.top + ScaleValue(state, 8) + ScaleValue(state, BaseShortcutIconSize) + ScaleValue(state, 4);
    nameRect.bottom = ghost.bottom - ScaleValue(state, 4);
    if (nameRect.right > nameRect.left && nameRect.bottom > nameRect.top) {
        DrawMenuText(state, dc, state->CommandFont, &nameRect, labelText, UiTextFaceCommand,
            palette->AccentText, UiTextAlignCenter);
    }
    RestoreDC(dc, saved);
}

// 标题栏图钉按钮：pinned = 锁定窗体（取消自动隐藏），否则恢复自动隐藏
static void PaintTitlePinButton(WindowState* state, HDC dc, const RECT* rect, BOOL pinned, BOOL hovered)
{
    const ThemePalette* palette = &state->Palette;
    int diameter = ScaleValue(state, palette->CornerRadius <= 2 ? 4 : palette->CornerRadius * 2);
    if (hovered) {
        HBRUSH hoverBg = CreateSolidBrush(MixColor(palette->TitleText, palette->TitleBackground, 0.82));
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        HGDIOBJ oldBrush = SelectObject(dc, hoverBg);
        RoundRect(dc, rect->left, rect->top, rect->right, rect->bottom, diameter, diameter);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(hoverBg);
    }

    COLORREF iconColor = pinned ? palette->TitleText : MixColor(palette->TitleText, palette->TitleBackground, 0.55);
    int centerX = (rect->left + rect->right) / 2;
    int centerY = (rect->top + rect->bottom) / 2;
    int unit = ScaleValue(state, 7);
    if (unit < 4) {
        unit = 4;
    }

    RECT head = { centerX - unit, centerY - unit, centerX + unit, centerY - unit / 2 };
    POINT body[4] = {
        { centerX - (unit * 3) / 5, centerY - unit / 2 },
        { centerX + (unit * 3) / 5, centerY - unit / 2 },
        { centerX + unit / 3, centerY + unit / 3 },
        { centerX - unit / 3, centerY + unit / 3 }
    };
    int needleTop = centerY + unit / 3;
    int needleBottom = centerY + unit;

    if (pinned) {
        HBRUSH brush = CreateSolidBrush(iconColor);
        HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        HGDIOBJ oldBrush = SelectObject(dc, brush);
        RoundRect(dc, head.left, head.top, head.right, head.bottom, unit / 2, unit / 2);
        Polygon(dc, body, 4);
        int needleHalf = ScaleValue(state, 1);
        if (needleHalf < 1) {
            needleHalf = 1;
        }
        RECT needle = { centerX - needleHalf, needleTop, centerX + needleHalf + 1, needleBottom };
        FillRect(dc, &needle, brush);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(brush);
    } else {
        int penWidth = ScaleValue(state, 2);
        if (penWidth < 1) {
            penWidth = 1;
        }
        HPEN pen = CreatePen(PS_SOLID, penWidth, iconColor);
        HGDIOBJ oldPen = SelectObject(dc, pen);
        HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(HOLLOW_BRUSH));
        RoundRect(dc, head.left, head.top, head.right, head.bottom, unit / 2, unit / 2);
        Polygon(dc, body, 4);
        MoveToEx(dc, centerX, needleTop, NULL);
        LineTo(dc, centerX, needleBottom);
        SelectObject(dc, oldBrush);
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }
}

// 获取与窗口同尺寸的持久化后备缓冲 DC（尺寸变化时重建），避免每帧重新分配位图
static HDC EnsureBackBuffer(WindowState* state, HDC targetDc, int width, int height)
{
    if (state->BackBufferDc != NULL && state->BackBufferWidth == width && state->BackBufferHeight == height) {
        return state->BackBufferDc;
    }
    if (state->BackBufferDc != NULL) {
        if (state->BackBufferOldBitmap != NULL) {
            SelectObject(state->BackBufferDc, state->BackBufferOldBitmap);
            state->BackBufferOldBitmap = NULL;
        }
        if (state->BackBufferBitmap != NULL) {
            DeleteObject(state->BackBufferBitmap);
            state->BackBufferBitmap = NULL;
        }
        DeleteDC(state->BackBufferDc);
        state->BackBufferDc = NULL;
        state->BackBufferWidth = 0;
        state->BackBufferHeight = 0;
    }
    HDC dc = CreateCompatibleDC(targetDc);
    if (dc == NULL) {
        return NULL;
    }
    HBITMAP bitmap = CreateCompatibleBitmap(targetDc, width, height);
    if (bitmap == NULL) {
        DeleteDC(dc);
        return NULL;
    }
    state->BackBufferOldBitmap = SelectObject(dc, bitmap);
    state->BackBufferBitmap = bitmap;
    state->BackBufferDc = dc;
    state->BackBufferWidth = width;
    state->BackBufferHeight = height;
    return dc;
}

static void FreeBackBuffer(WindowState* state)
{
    if (state->BackBufferDc == NULL) {
        return;
    }
    if (state->BackBufferOldBitmap != NULL) {
        SelectObject(state->BackBufferDc, state->BackBufferOldBitmap);
        state->BackBufferOldBitmap = NULL;
    }
    if (state->BackBufferBitmap != NULL) {
        DeleteObject(state->BackBufferBitmap);
        state->BackBufferBitmap = NULL;
    }
    DeleteDC(state->BackBufferDc);
    state->BackBufferDc = NULL;
    state->BackBufferWidth = 0;
    state->BackBufferHeight = 0;
}

static void PaintWindow(WindowState* state, HWND window)
{
    PAINTSTRUCT paint;
    HDC targetDc = BeginPaint(window, &paint);

    RECT client;
    GetClientRect(window, &client);
    int width = client.right - client.left;
    int height = client.bottom - client.top;
    if (width <= 0 || height <= 0) {
        EndPaint(window, &paint);
        return;
    }

    // 双缓冲绘制：先画到内存位图再一次性拷贝到窗口，避免悬停高亮/滚动时闪烁抖动
    HDC dc = EnsureBackBuffer(state, targetDc, width, height);
    if (dc == NULL) {
        dc = targetDc; // 内存不足时回退为直接绘制
    }
    if (state->TextRendererReady) {
        // 帧内所有文字先入队，稍后合并为一次 Direct2D 提交，显著降低单帧重绘耗时
        UiTextBeginFrame(dc, &client);
    }

    // 背景（支持柔和渐变）
    PaintVerticalGradient(dc, 0, 0, width, height,
        state->Palette.WindowBackground, state->Palette.WindowBackgroundBottom);

    int titleHeight = ScaleValue(state, BaseTitleBarHeight);
    int padding = ScaleValue(state, BasePadding);

    // 标题栏（渐变 + 底部分隔线）
    PaintVerticalGradient(dc, 0, 0, width, titleHeight,
        state->Palette.TitleBackground, state->Palette.TitleBackgroundBottom);
    int dividerHeight = ScaleValue(state, 1);
    if (dividerHeight < 1) {
        dividerHeight = 1;
    }
    FillColorRect(dc, 0, titleHeight - dividerHeight, width, titleHeight, state->Palette.TitleDivider);

    MenuLayout layout;
    ComputeMenuLayout(state, &layout);

    int savedDc = SaveDC(dc);
    SetBkMode(dc, TRANSPARENT);

    RECT titleTextRect = { padding, 0, layout.AddButtonRect.left - padding / 2, titleHeight - dividerHeight };
    DrawMenuText(state, dc, state->TitleFont, &titleTextRect, L"LiuyTools", UiTextFaceTitle,
        state->Palette.TitleText, UiTextAlignLeft);

    // 标题栏“＋ 添加”：纯文字链接样式（无按钮底框）
    BOOL addHovered = state->HoverKind == HoverAddButton;
    DrawMenuText(state, dc, state->BodyFont, &layout.AddButtonRect, L"＋ 添加", UiTextFaceBody,
        addHovered ? MixColor(state->Palette.TitleText, state->Palette.AccentText, 0.55) : state->Palette.TitleText,
        UiTextAlignCenter);

    // 标题栏右侧图钉按钮（锁定窗体 / 恢复自动隐藏）
    RECT pinRect = GetTitlePinButtonRect(state);
    PaintTitlePinButton(state, dc, &pinRect, state->Config.AutoHide == 0, state->HoverKind == HoverPinButton);

    // 折叠菜单内容
    int bodySavedDc = SaveDC(dc);
    IntersectClipRect(dc, 0, titleHeight, width, height);
    if (state->Menu.CategoryCount == 0) {
        RECT emptyRect = layout.ListRect;
        emptyRect.top += ScaleValue(state, 40);
        emptyRect.bottom = emptyRect.top + ScaleValue(state, 32);
        DrawMenuText(state, dc, state->TitleFont, &emptyRect, L"暂无菜单", UiTextFaceTitle,
            state->Palette.EmptyText, UiTextAlignCenter);
        emptyRect.top = emptyRect.bottom;
        emptyRect.bottom = emptyRect.top + ScaleValue(state, 28);
        DrawMenuText(state, dc, state->BodyFont, &emptyRect, L"点击右上角“＋ 添加”创建菜单", UiTextFaceBody,
            state->Palette.EmptyText, UiTextAlignCenter);
    } else {
        for (int index = 0; index < layout.RowCount; index++) {
            const MenuRowLayout* row = &layout.Rows[index];
            int rowSavedDc = SaveDC(dc);
            IntersectClipRect(dc, row->ClipRect.left, row->ClipRect.top, row->ClipRect.right, row->ClipRect.bottom);
            if (row->Kind == MenuRowCategory) {
                PaintCategoryRow(state, dc, row);
            } else if (row->Kind == MenuRowShortcut) {
                PaintShortcutRow(state, dc, row);
            } else {
                PaintAddShortcutRow(state, dc, row);
            }
            RestoreDC(dc, rowSavedDc);
        }
    }
    RestoreDC(dc, bodySavedDc);

    // 快捷方式拖动排序浮层（目标高亮 + 跟随鼠标的图标）
    if (state->TextRendererReady) {
        UiTextFlush(); // 先画好列表文字，避免回退浮层背景盖住后再被文字反盖
    }
    PaintShortcutDragOverlay(state, dc, width, height, &layout);

    // 垂直滚动条
    if (layout.MaxScroll > 0) {
        BOOL thumbActive = state->ScrollDragging || state->HoverKind == HoverScrollThumb;
        HBRUSH trackBrush = CreateSolidBrush(state->Palette.Track);
        HGDIOBJ trackOldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        HGDIOBJ trackOldBrush = SelectObject(dc, trackBrush);
        int trackRadius = (layout.ScrollTrackRect.right - layout.ScrollTrackRect.left) / 2;
        RoundRect(dc, layout.ScrollTrackRect.left, layout.ScrollTrackRect.top,
            layout.ScrollTrackRect.right, layout.ScrollTrackRect.bottom, trackRadius, trackRadius);
        SelectObject(dc, trackOldBrush);
        SelectObject(dc, trackOldPen);
        DeleteObject(trackBrush);

        HBRUSH thumbBrush = CreateSolidBrush(thumbActive ? state->Palette.ThumbHover : state->Palette.Thumb);
        HGDIOBJ thumbOldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        HGDIOBJ thumbOldBrush = SelectObject(dc, thumbBrush);
        RoundRect(dc, layout.ScrollThumbRect.left, layout.ScrollThumbRect.top,
            layout.ScrollThumbRect.right, layout.ScrollThumbRect.bottom, trackRadius, trackRadius);
        SelectObject(dc, thumbOldBrush);
        SelectObject(dc, thumbOldPen);
        DeleteObject(thumbBrush);
    }

    // 启动状态提示条（底部居中浮层）：深色圆角胶囊 + 柔和阴影，避免刺眼的纯色块
    if (state->LaunchFeedbackActive && state->LaunchStatusText[0] != L'\0') {
        // 先把已排队的列表文字画到位图上，避免被提示条背景覆盖后又显示在其上方
        if (state->TextRendererReady) {
            UiTextFlush();
        }
        int toastHeight = ScaleValue(state, 32);
        if (toastHeight < 24) {
            toastHeight = 24;
        }
        SelectObject(dc, state->BodyFont);
        int textWidth = state->TextRendererReady
            ? UiTextMeasureWidth(state->LaunchStatusText, UiTextFaceBody) : 0;
        if (textWidth <= 0) {
            SIZE textSize = { 0, 0 };
            GetTextExtentPoint32W(dc, state->LaunchStatusText, lstrlenW(state->LaunchStatusText), &textSize);
            textWidth = textSize.cx;
        }
        int maxToastWidth = width - ScaleValue(state, 24);
        int toastWidth = textWidth + ScaleValue(state, 36);
        if (toastWidth > maxToastWidth) {
            toastWidth = maxToastWidth;
        }
        RECT toast;
        toast.left = (width - toastWidth) / 2;
        toast.bottom = height - ScaleValue(state, 14);
        toast.top = toast.bottom - toastHeight;
        toast.right = toast.left + toastWidth;

        int toastShadowOffset = ScaleValue(state, 2);
        if (toastShadowOffset < 1) {
            toastShadowOffset = 1;
        }
        int toastRadius = toastHeight;
        HGDIOBJ toastOldPen = SelectObject(dc, GetStockObject(NULL_PEN));
        HBRUSH toastShadowBrush = CreateSolidBrush(MixColor(state->Palette.WindowBackground, RGB(0, 0, 0), 0.78));
        HGDIOBJ toastOldBrush = SelectObject(dc, toastShadowBrush);
        RoundRect(dc, toast.left, toast.top + toastShadowOffset, toast.right, toast.bottom + toastShadowOffset,
            toastRadius, toastRadius);
        SelectObject(dc, toastOldBrush);
        DeleteObject(toastShadowBrush);

        COLORREF toastColor = state->LaunchStatusFailed ? RGB(196, 48, 48) : RGB(52, 55, 62);
        HBRUSH toastBrush = CreateSolidBrush(toastColor);
        toastOldBrush = SelectObject(dc, toastBrush);
        RoundRect(dc, toast.left, toast.top, toast.right, toast.bottom, toastRadius, toastRadius);
        SelectObject(dc, toastOldBrush);
        SelectObject(dc, toastOldPen);
        DeleteObject(toastBrush);
        DrawMenuText(state, dc, state->BodyFont, &toast, state->LaunchStatusText, UiTextFaceBody,
            RGB(255, 255, 255), UiTextAlignCenter);
    }

    // 标题栏按钮悬浮提示
    if (state->TooltipVisible && (state->HoverKind == HoverAddButton || state->HoverKind == HoverPinButton)) {
        if (state->TextRendererReady) {
            UiTextFlush();
        }
        const wchar_t* tipText = state->HoverKind == HoverAddButton
            ? L"添加菜单"
            : (state->Config.AutoHide ? L"锁定窗体（固定显示）" : L"取消锁定（恢复自动隐藏）");
        RECT anchor = state->HoverKind == HoverAddButton ? layout.AddButtonRect : GetTitlePinButtonRect(state);
        SelectObject(dc, state->CommandFont);
        int tipTextWidth = state->TextRendererReady
            ? UiTextMeasureWidth(tipText, UiTextFaceCommand) : 0;
        if (tipTextWidth <= 0) {
            SIZE tipTextSize = { 0, 0 };
            GetTextExtentPoint32W(dc, tipText, lstrlenW(tipText), &tipTextSize);
            tipTextWidth = tipTextSize.cx;
        }
        int tipPadX = ScaleValue(state, 10);
        int tipHeight = ScaleValue(state, 26);
        int tipWidth = tipTextWidth + tipPadX * 2;
        int tipMargin = ScaleValue(state, 4);
        if (tipWidth > width - tipMargin * 2) {
            tipWidth = width - tipMargin * 2;
        }
        RECT tipRect;
        tipRect.left = (anchor.left + anchor.right - tipWidth) / 2;
        if (tipRect.left < tipMargin) {
            tipRect.left = tipMargin;
        }
        if (tipRect.left + tipWidth > width - tipMargin) {
            tipRect.left = width - tipMargin - tipWidth;
        }
        tipRect.top = titleHeight + ScaleValue(state, 6);
        tipRect.bottom = tipRect.top + tipHeight;
        tipRect.right = tipRect.left + tipWidth;
        int tipDiameter = ScaleValue(state, 8);
        HBRUSH tipBrush = CreateSolidBrush(RGB(40, 44, 52));
        HPEN tipPen = CreatePen(PS_SOLID, 1, state->Palette.CardBorder);
        HGDIOBJ tipOldPen = SelectObject(dc, tipPen);
        HGDIOBJ tipOldBrush = SelectObject(dc, tipBrush);
        RoundRect(dc, tipRect.left, tipRect.top, tipRect.right, tipRect.bottom, tipDiameter, tipDiameter);
        SelectObject(dc, tipOldBrush);
        SelectObject(dc, tipOldPen);
        DeleteObject(tipPen);
        DeleteObject(tipBrush);
        DrawMenuText(state, dc, state->CommandFont, &tipRect, tipText, UiTextFaceCommand,
            RGB(255, 255, 255), UiTextAlignCenter);
    }

    RestoreDC(dc, savedDc);

    // 窗口外边框
    if (state->Palette.WindowBorder != 0) {
        HBRUSH borderBrush = CreateSolidBrush(state->Palette.WindowBorder);
        RECT borderRect = { 0, 0, width, height };
        FrameRect(dc, &borderRect, borderBrush);
        DeleteObject(borderBrush);
    }

    if (state->TextRendererReady) {
        UiTextEndFrame(); // 提交剩余文字（含提示条/悬浮提示）
    }

    if (dc != targetDc) {
        BitBlt(targetDc, 0, 0, width, height, dc, 0, 0, SRCCOPY);
    }
    EndPaint(window, &paint);
}

// ---------------------------------------------------------------------------
// 窗口过程
// ---------------------------------------------------------------------------

static LRESULT CALLBACK MainWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    WindowState* state = NULL;
    if (message == WM_NCCREATE) {
        CREATESTRUCTW* create = (CREATESTRUCTW*)lParam;
        state = (WindowState*)create->lpCreateParams;
        if (state != NULL) {
            state->Window = window;
            SetWindowLongPtrW(window, GWLP_USERDATA, (LONG_PTR)state);
        }
    } else {
        state = (WindowState*)GetWindowLongPtrW(window, GWLP_USERDATA);
    }

    if (state == NULL) {
        return DefWindowProcW(window, message, wParam, lParam);
    }

    if (state->TaskbarCreatedMessage != 0 && message == state->TaskbarCreatedMessage) {
        state->TrayAdded = FALSE;
        AddTrayIcon(state);
        return 0;
    }

    switch (message) {
    case WM_PAINT:
        PaintWindow(state, window);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_NCHITTEST: {
        POINT point;
        point.x = (int)(short)LOWORD(lParam);
        point.y = (int)(short)HIWORD(lParam);
        ScreenToClient(window, &point);
        RECT addButton = GetTitleAddButtonRect(state);
        if (PtInRect(&addButton, point)) {
            return HTCLIENT; // “添加”文字响应鼠标点击
        }
        RECT pinButton = GetTitlePinButtonRect(state);
        if (PtInRect(&pinButton, point)) {
            return HTCLIENT; // 图钉按钮响应鼠标点击
        }
        int titleHeight = ScaleValue(state, BaseTitleBarHeight);
        if (point.y >= 0 && point.y < titleHeight) {
            return HTCAPTION; // 拖动标题栏移动窗体
        }
        return HTCLIENT;
    }

    case WM_NCRBUTTONUP:
    case WM_RBUTTONUP:
    case WM_CONTEXTMENU:
        ShowContextMenu(state);
        return 0;

    case WM_DROPFILES: {
        HDROP drop = (HDROP)wParam;
        if (state->ModalDialogOpen) {
            DragFinish(drop);
            return 0;
        }
        POINT dropPoint;
        DragQueryPoint(drop, &dropPoint);
        HandleDroppedFiles(state, drop, dropPoint);
        DragFinish(drop);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT point;
        point.x = (int)(short)LOWORD(lParam);
        point.y = (int)(short)HIWORD(lParam);
        state->LastCategoryClick = -1;
        HandleClientLeftClick(state, point);
        return 0;
    }

    case WM_LBUTTONDBLCLK: {
        POINT point;
        point.x = (int)(short)LOWORD(lParam);
        point.y = (int)(short)HIWORD(lParam);
        MenuLayout layout;
        ComputeMenuLayout(state, &layout);
        for (int index = 0; index < layout.RowCount; index++) {
            const MenuRowLayout* row = &layout.Rows[index];
            if (row->Kind != MenuRowCategory) {
                continue;
            }
            if (!PtInRect(&row->Rect, point) || !PtInRect(&row->ClipRect, point)) {
                continue;
            }
            if (PtInRect(&row->DeleteRect, point)) {
                return 0;
            }
            // 第一次点击已切换展开状态，这里静默还原后再打开重命名
            if (state->LastCategoryClick == row->CategoryIndex) {
                RevertLastCategoryToggle(state, row->CategoryIndex);
            }
            state->LastCategoryClick = -1;
            HandleRenameCategory(state, row->CategoryIndex);
            return 0;
        }
        return 0;
    }

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && (state->ShortcutDragActive || state->CategoryDragActive)) {
            SetCursor(LoadCursorW(NULL, IDC_SIZEALL));
            return TRUE;
        }
        break;

    case WM_LBUTTONUP:
        if (state->ScrollDragging) {
            state->ScrollDragging = FALSE;
            if (GetCapture() == window) {
                ReleaseCapture();
            }
            InvalidateRect(window, NULL, FALSE);
            return 0;
        }
        if (FinishShortcutPointerUp(state)) {
            return 0;
        }
        break;

    case WM_CAPTURECHANGED:
        if (state->ScrollDragging) {
            state->ScrollDragging = FALSE;
            InvalidateRect(window, NULL, FALSE);
        }
        if (IsShortcutPointerBusy(state)) {
            // 捕获被其它窗口夺走：取消本次按下 / 拖动，不启动快捷方式
            state->PointerDownActive = FALSE;
            state->PointerDownIsCategory = FALSE;
            state->ShortcutDragActive = FALSE;
            state->CategoryDragActive = FALSE;
            state->CategoryDragTargetValid = FALSE;
            state->DragTargetValid = FALSE;
            state->DragTargetOnHeader = FALSE;
            DestroyDragGhost(state);
            InvalidateDragScrollTimer(state);
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;

    case WM_KEYDOWN: {
        if (!state->ShouldShow) {
            break;
        }
        if (wParam == VK_ESCAPE && IsShortcutPointerBusy(state)) {
            CancelShortcutDrag(state);
            return 0;
        }
        int step = ScaleValue(state, BaseMenuRowHeight) + ScaleValue(state, BaseMenuRowGap);
        MenuLayout layout;
        ComputeMenuLayout(state, &layout);
        switch (wParam) {
        case VK_UP:
            ScrollMenuBy(state, -step);
            return 0;
        case VK_DOWN:
            ScrollMenuBy(state, step);
            return 0;
        case VK_PRIOR:
            ScrollMenuBy(state, -layout.PageScroll);
            return 0;
        case VK_NEXT:
            ScrollMenuBy(state, layout.PageScroll);
            return 0;
        case VK_HOME:
            ScrollMenuBy(state, -layout.MaxScroll);
            return 0;
        case VK_END:
            ScrollMenuBy(state, layout.MaxScroll);
            return 0;
        default:
            break;
        }
        break;
    }

    case WM_MOUSEMOVE: {
        POINT point;
        point.x = (int)(short)LOWORD(lParam);
        point.y = (int)(short)HIWORD(lParam);
        if (state->ScrollDragging) {
            UpdateScrollDrag(state, point.y);
            KillTimer(window, TimerIdHideDelay);
            return 0;
        }
        if (IsShortcutPointerBusy(state)) {
            KillTimer(window, TimerIdHideDelay);
            UpdateShortcutPointerMove(state, point);
            return 0;
        }
        if (UpdateHoverState(state, point)) {
            InvalidateRect(window, NULL, FALSE);
        }
        KillTimer(window, TimerIdHideDelay);
        if (state->ShouldShow) {
            StartTrackingMouse(state);
        } else if (!state->IsDragging && !state->MenuOpen) {
            ApplyVisibility(state, TRUE, TRUE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        state->TrackingMouse = FALSE;
        KillTimer(window, TimerIdTooltip);
        state->TooltipVisible = FALSE;
        if (state->HoverKind != HoverNone) {
            state->HoverKind = HoverNone;
            state->HoverCategory = -1;
            state->HoverShortcut = -1;
            InvalidateRect(window, NULL, FALSE);
        }
        if (state->ShouldShow && state->Config.AutoHide && !state->IsDragging && !state->MenuOpen &&
            !IsShortcutPointerBusy(state)) {
            UINT delay = state->Config.HideDelayMs > 0 ? (UINT)state->Config.HideDelayMs : 1;
            SetTimer(window, TimerIdHideDelay, delay, NULL);
        }
        return 0;

    case WM_MOUSEWHEEL: {
        if (!state->ShouldShow || state->ScrollDragging || IsShortcutPointerBusy(state)) {
            return 0;
        }
        int delta = (int)(short)HIWORD(wParam);
        int lines = delta / WHEEL_DELTA;
        if (lines == 0) {
            lines = delta > 0 ? 1 : -1;
        }
        int step = ScaleValue(state, BaseMenuRowHeight) + ScaleValue(state, BaseMenuRowGap);
        ScrollMenuBy(state, -lines * step);
        return 0;
    }

    case WM_TIMER:
        if (wParam == TimerIdAnimation) {
            OnAnimationTimer(state);
            return 0;
        }
        if (wParam == TimerIdHideDelay) {
            KillTimer(window, TimerIdHideDelay);
            if (state->ShouldShow && state->Config.AutoHide && !state->IsDragging && !state->MenuOpen &&
                !IsShortcutPointerBusy(state) && !IsCursorInsideWindow(window)) {
                ApplyVisibility(state, FALSE, TRUE);
            }
            return 0;
        }
        if (wParam == TimerIdDragScroll) {
            OnDragScrollTimer(state);
            return 0;
        }
        if (wParam == TimerIdExpandAnimation) {
            OnExpandTimer(state);
            return 0;
        }
        if (wParam == TimerIdEdgeMonitor) {
            OnEdgeMonitorTimer(state);
            return 0;
        }
        if (wParam == TimerIdLaunchStatus) {
            KillTimer(window, TimerIdLaunchStatus);
            state->LaunchFeedbackActive = FALSE;
            state->LaunchStatusText[0] = L'\0';
            InvalidateRect(window, NULL, FALSE);
            return 0;
        }
        if (wParam == TimerIdTooltip) {
            KillTimer(window, TimerIdTooltip);
            if (state->HoverKind == HoverAddButton || state->HoverKind == HoverPinButton) {
                state->TooltipVisible = TRUE;
                InvalidateRect(window, NULL, FALSE);
            }
            return 0;
        }
        break;

    case WM_ENTERSIZEMOVE:
        state->IsDragging = TRUE;
        KillTimer(window, TimerIdHideDelay);
        LoggerInfo(L"开始拖动窗体");
        return 0;

    case WM_EXITSIZEMOVE:
        if (state->IsDragging) {
            state->IsDragging = FALSE;
            SnapToEdge(state);
        }
        return 0;

    case TrayCallbackMessage:
        HandleTrayClick(state, LOWORD(lParam));
        return 0;

    case ActivateInstanceMessage:
        if (!state->ModalDialogOpen) {
            state->DockMonitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
            ApplyVisibility(state, TRUE, TRUE);
            SetForegroundWindow(window);
        }
        return 0;

    case IconLoadedMessage: {
        IconLoadResult* result = (IconLoadResult*)lParam;
        if (result == NULL) {
            return 0;
        }
        ShortcutIconCacheEntry* cache = result->Kind == IconLoadShortcut ? state->IconCache : state->CategoryIconCache;
        int count = result->Kind == IconLoadShortcut ? state->IconCacheCount : state->CategoryIconCacheCount;
        UINT hash = HashIconKey(result->Key);
        BOOL updated = FALSE;
        for (int index = 0; index < count; index++) {
            ShortcutIconCacheEntry* entry = &cache[index];
            if (!entry->Ready && entry->Hash == hash && entry->Size == result->Size &&
                wcscmp(entry->Command, result->Key) == 0) {
                entry->Icon = result->Icon;
                entry->Ready = TRUE;
                result->Icon = NULL;
                updated = TRUE;
                break;
            }
        }
        if (result->Icon != NULL) {
            // 缓存条目已被淘汰（或图标已变更/清除），丢弃本次结果
            DestroyIcon(result->Icon);
        }
        HeapFree(GetProcessHeap(), 0, result);
        if (updated) {
            InvalidateRect(window, NULL, FALSE);
        }
        return 0;
    }

    case LaunchResultMessage: {
        LaunchRequest* request = (LaunchRequest*)lParam;
        if (request == NULL) {
            return 0;
        }
        INT_PTR result = request->Result;
        int categoryIndex = request->CategoryIndex;
        int shortcutIndex = request->ShortcutIndex;
        wchar_t name[MenuNameCapacity];
        wchar_t command[MenuPathCapacity];
        StringCchCopyW(name, ARRAYSIZE(name), request->Name);
        StringCchCopyW(command, ARRAYSIZE(command), request->Command);
        HeapFree(GetProcessHeap(), 0, request);

        wchar_t statusText[160];
        if (result <= 32) {
            StringCchPrintfW(statusText, ARRAYSIZE(statusText), L"启动失败：%ls", name);
            ShowLaunchStatus(state, categoryIndex, shortcutIndex, TRUE, statusText);
            LoggerError(L"启动快捷方式失败：%ls（命令：%ls，错误码：%d）", name, command, (int)result);
            MessageBoxW(state->Window, L"无法启动该快捷方式，请检查命令是否正确。", L"抽屉菜单", MB_OK | MB_ICONWARNING);
        } else {
            StringCchPrintfW(statusText, ARRAYSIZE(statusText), L"已启动：%ls", name);
            ShowLaunchStatus(state, categoryIndex, shortcutIndex, FALSE, statusText);
            LoggerInfo(L"启动快捷方式：%ls（命令：%ls）", name, command);
        }
        return 0;
    }

    case WM_DPICHANGED: {
        state->Dpi = HIWORD(wParam);
        if (state->Dpi == 0) {
            state->Dpi = BaseDpi;
        }
        CreateWindowFonts(state);
        if (state->TextRendererReady) {
            UiTextSetDpi((int)state->Dpi);
        }
        RECT* suggested = (RECT*)lParam;
        if (state->IsDragging && suggested != NULL) {
            SetWindowPos(window, NULL, suggested->left, suggested->top,
                suggested->right - suggested->left, suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            if (state->ShouldShow) {
                state->DockMonitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
            }
            ApplyVisibility(state, state->ShouldShow, FALSE);
        }
        InvalidateRect(window, NULL, TRUE);
        return 0;
    }

    case WM_DISPLAYCHANGE:
        if (!state->IsDragging) {
            if (state->ShouldShow) {
                state->DockMonitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
            }
            ApplyVisibility(state, state->ShouldShow, FALSE);
        } else {
            InvalidateRect(window, NULL, TRUE);
        }
        return 0;

    case WM_DESTROY:
        LoggerInfo(L"主窗体销毁");
        RemoveTrayIcon(state);
        // 各类修改已即时保存；退出时只补写真正未落盘的修改，避免每次退出都重复写盘拖慢退出
        if (state->WindowConfigDirty) {
            SaveWindowConfig(state);
        }
        if (state->MenuConfigDirty) {
            SaveMenuConfig(state);
        }
        PostQuitMessage(0);
        return 0;

    case WM_NCDESTROY:
        IconLoaderShutdown();
        UiTextShutdown();
        DestroyDragGhost(state);
        FreeBackBuffer(state);
        RemoveTrayIcon(state);
        if (MouseWheelHook != NULL) {
            UnhookWindowsHookEx(MouseWheelHook);
            MouseWheelHook = NULL;
        }
        for (int index = 0; index < state->IconCacheCount; index++) {
            if (state->IconCache[index].Icon != NULL) {
                DestroyIcon(state->IconCache[index].Icon);
            }
        }
        for (int index = 0; index < state->CategoryIconCacheCount; index++) {
            if (state->CategoryIconCache[index].Icon != NULL) {
                DestroyIcon(state->CategoryIconCache[index].Icon);
            }
        }
        if (state->TitleFont != NULL) {
            DeleteObject(state->TitleFont);
        }
        if (state->CategoryFont != NULL) {
            DeleteObject(state->CategoryFont);
        }
        if (state->BodyFont != NULL) {
            DeleteObject(state->BodyFont);
        }
        if (state->CommandFont != NULL) {
            DeleteObject(state->CommandFont);
        }
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        if (MainWindowState == state) {
            MainWindowState = NULL;
        }
        HeapFree(GetProcessHeap(), 0, state);
        return DefWindowProcW(window, message, wParam, lParam);

    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// ---------------------------------------------------------------------------
// 对外接口
// ---------------------------------------------------------------------------

// Windows 11：为无边框窗体启用系统圆角（旧系统自动忽略）
static void ApplyRoundedWindowCorner(HWND window)
{
    typedef HRESULT (WINAPI *DwmSetWindowAttributeFunction)(HWND, DWORD, LPCVOID, DWORD);
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (dwm == NULL) {
        return;
    }
    FARPROC proc = GetProcAddress(dwm, "DwmSetWindowAttribute");
    DwmSetWindowAttributeFunction setAttribute = NULL;
    if (proc != NULL && sizeof(setAttribute) == sizeof(proc)) {
        MoveMemory(&setAttribute, &proc, sizeof(setAttribute));
    }
    if (setAttribute != NULL) {
        DWORD preference = 2; // DWMWCP_ROUND
        setAttribute(window, 33, &preference, sizeof(preference)); // DWMWA_WINDOW_CORNER_PREFERENCE
    }
    FreeLibrary(dwm);
}

BOOL MainWindowCreate(HINSTANCE instance, const AppConfig* config)
{
    if (config == NULL) {
        return FALSE;
    }
    if (MainWindowState != NULL) {
        return TRUE;
    }

    WindowState* state = (WindowState*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(WindowState));
    if (state == NULL) {
        return FALSE;
    }
    state->Instance = instance;
    state->Config = *config;
    ConfigClamp(&state->Config);
    UpdateThemePalette(state);
    state->Dpi = BaseDpi;
    state->HoverCategory = -1;
    state->HoverShortcut = -1;
    state->ContextCategoryIndex = -1;
    state->LastCategoryClick = -1;

    wchar_t menuFile[MAX_PATH];
    if (AppPathGetMenuFile(menuFile, ARRAYSIZE(menuFile))) {
        MenuLoadResult menuResult = MenuStoreLoad(&state->Menu, menuFile);
        if (menuResult == MenuLoadSuccess) {
            LoggerInfo(L"已加载抽屉菜单：%ls（共 %d 个菜单）", menuFile, state->Menu.CategoryCount);
        } else if (menuResult == MenuLoadMissing) {
            MenuStoreSetDefaults(&state->Menu);
            LoggerInfo(L"未找到抽屉菜单配置，使用默认菜单并写入：%ls", menuFile);
            if (!MenuStoreSave(&state->Menu, menuFile)) {
                LoggerError(L"默认抽屉菜单写入失败：%ls", menuFile);
            }
        } else {
            LoggerError(L"抽屉菜单配置读取失败，保留原文件不覆盖，本次使用默认菜单：%ls", menuFile);
            MenuStoreSetDefaults(&state->Menu);
        }
    } else {
        MenuStoreSetDefaults(&state->Menu);
    }

    WNDCLASSEXW windowClass = { 0 };
    windowClass.cbSize = sizeof(windowClass);
    windowClass.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    windowClass.lpfnWndProc = MainWindowProc;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(NULL, IDC_ARROW);
    windowClass.hIcon = LoadIconW(NULL, IDI_APPLICATION);
    windowClass.lpszClassName = MainWindowClassName;
    if (!RegisterClassExW(&windowClass)) {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            HeapFree(GetProcessHeap(), 0, state);
            return FALSE;
        }
    }

    state->TaskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarCreated");
    HWND window = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, MainWindowClassName, L"LiuyTools", WS_POPUP,
        0, 0, 100, 100, NULL, NULL, instance, state);
    if (window == NULL) {
        HeapFree(GetProcessHeap(), 0, state);
        return FALSE;
    }
    MainWindowState = state;
    IconLoaderEnsureStarted(window);
    // 后台预加载全部快捷方式与自定义菜单图标（界面不等待，首次展开/滚动时图标已就绪）
    for (int categoryIndex = 0; categoryIndex < state->Menu.CategoryCount; categoryIndex++) {
        MenuCategory* category = &state->Menu.Categories[categoryIndex];
        if (category->IconPath[0] != L'\0') {
            GetCategoryIcon(state, category->IconPath);
        }
        for (int shortcutIndex = 0; shortcutIndex < category->ShortcutCount; shortcutIndex++) {
            GetShortcutIcon(state, category->Shortcuts[shortcutIndex].Command);
        }
    }
    ApplyRoundedWindowCorner(window);
    DragAcceptFiles(window, TRUE); // 允许从资源管理器拖入文件创建快捷方式
    if (MouseWheelHook == NULL) {
        MouseWheelHook = SetWindowsHookExW(WH_MOUSE_LL, MouseWheelHookProc, GetModuleHandleW(NULL), 0);
    }
    state->DockMonitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);

    state->Dpi = DpiSupportGetForWindow(window);
    if (state->Dpi == 0) {
        state->Dpi = BaseDpi;
    }
    state->TextRendererReady = UiTextInit();
    if (state->TextRendererReady) {
        UiTextSetDpi((int)state->Dpi);
    }
    CreateWindowFonts(state);
    AddTrayIcon(state);

    // 初始位置放在屏幕边缘外，首次显示时从边缘滑出
    RECT initialRect = ComputePanelRect(state, FALSE);
    SetWindowRect(window, &initialRect);
    state->ShouldShow = FALSE;

    LoggerInfo(L"主窗体已创建（停靠=%ls，面板厚度=%d，自动隐藏=%ls，界面风格=%ls，菜单=%d 个）",
        GetEdgeDisplayName(state->Config.Edge), state->Config.PanelSize,
        state->Config.AutoHide ? L"开启" : L"关闭", ConfigThemeToText(state->Config.Theme),
        state->Menu.CategoryCount);

    return TRUE;
}

void MainWindowShow(void)
{
    if (MainWindowState == NULL || MainWindowState->Window == NULL) {
        return;
    }
    ShowWindow(MainWindowState->Window, SW_SHOWNOACTIVATE);
    // 从屏幕边缘外滑入到停靠位置
    ApplyVisibility(MainWindowState, TRUE, TRUE);
}

void MainWindowDestroy(void)
{
    if (MainWindowState != NULL && MainWindowState->Window != NULL) {
        DestroyWindow(MainWindowState->Window);
    }
}

HWND MainWindowGetHandle(void)
{
    return MainWindowState != NULL ? MainWindowState->Window : NULL;
}

void MainWindowActivateExisting(void)
{
    // 首个实例可能刚取得互斥体、主窗体尚未创建完成，短暂重试
    for (int attempt = 0; attempt < 20; attempt++) {
        HWND window = FindWindowW(MainWindowClassName, NULL);
        if (window != NULL) {
            PostMessageW(window, ActivateInstanceMessage, 0, 0);
            return;
        }
        Sleep(50);
    }
}
