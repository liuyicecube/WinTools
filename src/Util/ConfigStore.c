#include "ConfigStore.h"
#include <strsafe.h>
#include <wchar.h>
#include <string.h>
#include <stdlib.h>

void ConfigSetDefaults(AppConfig* config)
{
    if (config == NULL) {
        return;
    }
    config->Edge = DockEdgeRight;
    config->PanelSize = 320;
    config->AutoHide = 1;
    config->HideDelayMs = 500;
    config->AnimationMs = 200;
    config->Theme = ThemeWin11;
    config->AccentColor = 0;
}

void ConfigClamp(AppConfig* config)
{
    if (config == NULL) {
        return;
    }
    if (config->Edge < DockEdgeLeft || config->Edge > DockEdgeBottom) {
        config->Edge = DockEdgeRight;
    }
    if (config->PanelSize < 160) {
        config->PanelSize = 160;
    }
    if (config->PanelSize > 1200) {
        config->PanelSize = 1200;
    }
    config->AutoHide = config->AutoHide ? 1 : 0;
    if (config->HideDelayMs < 0) {
        config->HideDelayMs = 0;
    }
    if (config->HideDelayMs > 5000) {
        config->HideDelayMs = 5000;
    }
    if (config->AnimationMs < 0) {
        config->AnimationMs = 0;
    }
    if (config->AnimationMs > 1000) {
        config->AnimationMs = 1000;
    }
    if (config->Theme < ThemeClassic || config->Theme > ThemeWin11) {
        config->Theme = ThemeWin11;
    }
    if (config->AccentColor < 0) {
        config->AccentColor = 0;
    } else {
        config->AccentColor &= 0xFFFFFF;
    }
}

const wchar_t* ConfigThemeToText(int theme)
{
    switch ((ThemeStyle)theme) {
    case ThemeClassic:
        return L"Classic";
    case ThemeWin7:
        return L"Win7";
    case ThemeWin11:
    default:
        return L"Win11";
    }
}

int ConfigThemeFromText(const wchar_t* text)
{
    if (text == NULL) {
        return ThemeWin11;
    }
    if (lstrcmpiW(text, L"Classic") == 0) {
        return ThemeClassic;
    }
    if (lstrcmpiW(text, L"Win7") == 0) {
        return ThemeWin7;
    }
    return ThemeWin11;
}

const wchar_t* ConfigEdgeToText(DockEdge edge)
{
    switch (edge) {
    case DockEdgeLeft:
        return L"Left";
    case DockEdgeTop:
        return L"Top";
    case DockEdgeBottom:
        return L"Bottom";
    case DockEdgeRight:
    default:
        return L"Right";
    }
}

DockEdge ConfigEdgeFromText(const wchar_t* text)
{
    if (text == NULL) {
        return DockEdgeRight;
    }
    if (lstrcmpiW(text, L"Left") == 0) {
        return DockEdgeLeft;
    }
    if (lstrcmpiW(text, L"Top") == 0) {
        return DockEdgeTop;
    }
    if (lstrcmpiW(text, L"Bottom") == 0) {
        return DockEdgeBottom;
    }
    return DockEdgeRight;
}

static void TrimConfigText(wchar_t* text)
{
    if (text == NULL) {
        return;
    }
    int length = lstrlenW(text);
    int start = 0;
    while (start < length && (text[start] == L' ' || text[start] == L'\t')) {
        start++;
    }
    int end = length;
    while (end > start && (text[end - 1] == L' ' || text[end - 1] == L'\t' || text[end - 1] == L'\r')) {
        end--;
    }
    int newLength = end - start;
    if (start > 0 && newLength > 0) {
        memmove(text, text + start, (size_t)newLength * sizeof(wchar_t));
    }
    text[newLength] = L'\0';
}

// 读取配置文件文本：支持 UTF-8 / UTF-16LE / ANSI(GBK)
static wchar_t* ReadConfigText(const wchar_t* filePath)
{
    HANDLE file = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    LARGE_INTEGER fileSize;
    if (!GetFileSizeEx(file, &fileSize) || fileSize.QuadPart < 0 || fileSize.QuadPart > 1024 * 1024) {
        CloseHandle(file);
        return NULL;
    }
    DWORD byteCount = (DWORD)fileSize.QuadPart;
    BYTE* bytes = (BYTE*)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)byteCount + 2);
    if (bytes == NULL) {
        CloseHandle(file);
        return NULL;
    }
    DWORD totalRead = 0;
    while (totalRead < byteCount) {
        DWORD chunk = 0;
        if (!ReadFile(file, bytes + totalRead, byteCount - totalRead, &chunk, NULL) || chunk == 0) {
            break;
        }
        totalRead += chunk;
    }
    CloseHandle(file);
    bytes[totalRead] = 0;
    bytes[totalRead + 1] = 0;

    wchar_t* wide = NULL;
    if (totalRead >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
        DWORD wcharCount = (totalRead - 2) / 2;
        wide = (wchar_t*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ((size_t)wcharCount + 1) * sizeof(wchar_t));
        if (wide != NULL) {
            memcpy(wide, bytes + 2, (size_t)wcharCount * sizeof(wchar_t));
        }
    } else {
        const BYTE* textStart = bytes;
        DWORD textLength = totalRead;
        UINT codePage = CP_ACP;
        if (totalRead >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
            textStart = bytes + 3;
            textLength = totalRead - 3;
            codePage = CP_UTF8;
        }
        if (textLength > 0) {
            int wideCount = MultiByteToWideChar(codePage, 0, (const char*)textStart, (int)textLength, NULL, 0);
            if (wideCount > 0) {
                wide = (wchar_t*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, ((size_t)wideCount + 1) * sizeof(wchar_t));
                if (wide != NULL) {
                    MultiByteToWideChar(codePage, 0, (const char*)textStart, (int)textLength, wide, wideCount);
                }
            }
        } else {
            wide = (wchar_t*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(wchar_t));
        }
    }
    HeapFree(GetProcessHeap(), 0, bytes);
    return wide;
}

ConfigLoadResult ConfigLoad(AppConfig* config, const wchar_t* filePath)
{
    if (config == NULL || filePath == NULL) {
        return ConfigLoadFailed;
    }
    ConfigSetDefaults(config);

    DWORD attributes = GetFileAttributesW(filePath);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return ConfigLoadMissing;
        }
        return ConfigLoadFailed;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return ConfigLoadFailed;
    }

    wchar_t* text = ReadConfigText(filePath);
    if (text == NULL) {
        return ConfigLoadFailed;
    }

    wchar_t* cursor = text;
    while (*cursor != L'\0') {
        wchar_t* lineStart = cursor;
        while (*cursor != L'\0' && *cursor != L'\r' && *cursor != L'\n') {
            cursor++;
        }
        wchar_t saved = *cursor;
        *cursor = L'\0';
        if (saved == L'\r' && cursor[1] == L'\n') {
            cursor += 2;
        } else if (saved != L'\0') {
            cursor += 1;
        }

        TrimConfigText(lineStart);
        if (lineStart[0] == L'\0' || lineStart[0] == L'[' || lineStart[0] == L';' || lineStart[0] == L'#') {
            continue;
        }
        wchar_t* equals = wcschr(lineStart, L'=');
        if (equals == NULL) {
            continue;
        }
        *equals = L'\0';
        wchar_t* key = lineStart;
        wchar_t* value = equals + 1;
        TrimConfigText(key);
        TrimConfigText(value);

        if (lstrcmpiW(key, L"DockEdge") == 0) {
            config->Edge = ConfigEdgeFromText(value);
        } else if (lstrcmpiW(key, L"PanelSize") == 0) {
            config->PanelSize = (int)wcstol(value, NULL, 10);
        } else if (lstrcmpiW(key, L"AutoHide") == 0) {
            config->AutoHide = (int)wcstol(value, NULL, 10);
        } else if (lstrcmpiW(key, L"HideDelayMs") == 0) {
            config->HideDelayMs = (int)wcstol(value, NULL, 10);
        } else if (lstrcmpiW(key, L"AnimationMs") == 0) {
            config->AnimationMs = (int)wcstol(value, NULL, 10);
        } else if (lstrcmpiW(key, L"Theme") == 0) {
            config->Theme = ConfigThemeFromText(value);
        } else if (lstrcmpiW(key, L"AccentColor") == 0) {
            config->AccentColor = (int)wcstol(value, NULL, 10);
        }
        // 旧版 HandleSize 等未知键直接忽略
    }
    HeapFree(GetProcessHeap(), 0, text);
    ConfigClamp(config);
    return ConfigLoadSuccess;
}

BOOL ConfigSave(const AppConfig* config, const wchar_t* filePath)
{
    if (config == NULL || filePath == NULL) {
        return FALSE;
    }

    wchar_t content[512];
    HRESULT hr = StringCchPrintfW(content, ARRAYSIZE(content),
        L"[Window]\r\n"
        L"DockEdge=%ls\r\n"
        L"PanelSize=%d\r\n"
        L"AutoHide=%d\r\n"
        L"HideDelayMs=%d\r\n"
        L"AnimationMs=%d\r\n"
        L"Theme=%ls\r\n"
        L"AccentColor=%d\r\n",
        ConfigEdgeToText(config->Edge), config->PanelSize, config->AutoHide,
        config->HideDelayMs, config->AnimationMs, ConfigThemeToText(config->Theme), config->AccentColor);
    if (FAILED(hr)) {
        return FALSE;
    }

    int utf8Length = WideCharToMultiByte(CP_UTF8, 0, content, -1, NULL, 0, NULL, NULL);
    if (utf8Length <= 1) {
        return FALSE;
    }
    char utf8[1024];
    if (utf8Length > (int)sizeof(utf8)) {
        return FALSE;
    }
    WideCharToMultiByte(CP_UTF8, 0, content, -1, utf8, utf8Length, NULL, NULL);
    DWORD byteCount = (DWORD)(utf8Length - 1);

    // 原子写入：先写临时文件，再替换目标文件。
    // 不强制 FlushFileBuffers / MOVEFILE_WRITE_THROUGH：退出或修改设置时保存配置，
    // 同步等待磁盘刷写会在慢盘或安全软件扫描时造成卡顿，交给系统写回缓存即可。
    wchar_t tempPath[MAX_PATH * 2];
    if (FAILED(StringCchPrintfW(tempPath, ARRAYSIZE(tempPath), L"%ls.tmp", filePath))) {
        return FALSE;
    }
    DeleteFileW(tempPath);
    HANDLE file = CreateFileW(tempPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return FALSE;
    }
    DWORD written = 0;
    BOOL writeOk = WriteFile(file, utf8, byteCount, &written, NULL) && written == byteCount;
    CloseHandle(file);
    if (!writeOk) {
        DeleteFileW(tempPath);
        return FALSE;
    }
    if (!MoveFileExW(tempPath, filePath, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tempPath);
        return FALSE;
    }
    return TRUE;
}
