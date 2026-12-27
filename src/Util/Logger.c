#include "Logger.h"
#include <strsafe.h>
#include <stdarg.h>

static wchar_t LogDirectoryPath[MAX_PATH];
static BOOL LoggerReady;
static CRITICAL_SECTION LogLock;
static BOOL LogLockReady;

// 清理超过保留天数的旧日志（*.log / *.log.1）
static void CleanupOldLogs(void)
{
    wchar_t searchPath[MAX_PATH];
    if (FAILED(StringCchPrintfW(searchPath, ARRAYSIZE(searchPath), L"%ls\\*.log*", LogDirectoryPath))) {
        return;
    }
    WIN32_FIND_DATAW findData;
    HANDLE findHandle = FindFirstFileW(searchPath, &findData);
    if (findHandle == INVALID_HANDLE_VALUE) {
        return;
    }
    ULARGE_INTEGER now;
    FILETIME nowFileTime;
    GetSystemTimeAsFileTime(&nowFileTime);
    now.LowPart = nowFileTime.dwLowDateTime;
    now.HighPart = nowFileTime.dwHighDateTime;
    const ULONGLONG maxAge = 30ULL * 24ULL * 3600ULL * 10000000ULL; // 30 天
    do {
        if (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            continue;
        }
        ULARGE_INTEGER lastWrite;
        lastWrite.LowPart = findData.ftLastWriteTime.dwLowDateTime;
        lastWrite.HighPart = findData.ftLastWriteTime.dwHighDateTime;
        if (now.QuadPart > lastWrite.QuadPart && now.QuadPart - lastWrite.QuadPart > maxAge) {
            wchar_t filePath[MAX_PATH * 2];
            if (SUCCEEDED(StringCchPrintfW(filePath, ARRAYSIZE(filePath), L"%ls\\%ls", LogDirectoryPath, findData.cFileName))) {
                DeleteFileW(filePath);
            }
        }
    } while (FindNextFileW(findHandle, &findData));
    FindClose(findHandle);
}

BOOL LoggerInit(const wchar_t* logDirectory)
{
    if (logDirectory == NULL || logDirectory[0] == L'\0') {
        return FALSE;
    }
    if (!LogLockReady) {
        if (!InitializeCriticalSectionAndSpinCount(&LogLock, 0x40000000)) {
            return FALSE;
        }
        LogLockReady = TRUE;
    }
    StringCchCopyW(LogDirectoryPath, ARRAYSIZE(LogDirectoryPath), logDirectory);
    CleanupOldLogs();
    LoggerReady = TRUE;
    return TRUE;
}

void LoggerShutdown(void)
{
    LoggerReady = FALSE;
}

static void WriteLogEntry(const wchar_t* level, const wchar_t* format, va_list args)
{
    if (!LoggerReady) {
        return;
    }

    wchar_t message[1024];
    if (FAILED(StringCchVPrintfW(message, ARRAYSIZE(message), format, args))) {
        StringCchCopyW(message, ARRAYSIZE(message), L"(日志内容过长，已截断)");
    }

    SYSTEMTIME now;
    GetLocalTime(&now);

    wchar_t line[1400];
    StringCchPrintfW(line, ARRAYSIZE(line), L"[%04u-%02u-%02u %02u:%02u:%02u] [%ls] %ls\r\n",
        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, level, message);

    char utf8Line[6000];
    int converted = WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8Line, (int)sizeof(utf8Line), NULL, NULL);
    if (converted <= 1) {
        return;
    }

    wchar_t filePath[MAX_PATH];
    HRESULT hr = StringCchPrintfW(filePath, ARRAYSIZE(filePath), L"%ls\\%04u-%02u-%02u.log",
        LogDirectoryPath, now.wYear, now.wMonth, now.wDay);
    if (FAILED(hr)) {
        return;
    }

    DWORD byteCount = (DWORD)(converted - 1); // 不含结尾 '\0'
    EnterCriticalSection(&LogLock);
    // 单日日志超过 5MB 时滚动为 .log.1
    WIN32_FILE_ATTRIBUTE_DATA fileInfo;
    if (GetFileAttributesExW(filePath, GetFileExInfoStandard, &fileInfo) &&
        fileInfo.nFileSizeHigh == 0 && fileInfo.nFileSizeLow > 5u * 1024u * 1024u) {
        wchar_t rotatedPath[MAX_PATH * 2];
        if (SUCCEEDED(StringCchPrintfW(rotatedPath, ARRAYSIZE(rotatedPath), L"%ls.1", filePath))) {
            MoveFileExW(filePath, rotatedPath, MOVEFILE_REPLACE_EXISTING);
        }
    }
    HANDLE file = CreateFileW(filePath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(file, utf8Line, byteCount, &written, NULL);
        CloseHandle(file);
    }
    LeaveCriticalSection(&LogLock);
}

// 仅记录错误日志：普通操作日志（INFO）与警告（WARN）不再写入日志文件
void LoggerInfo(const wchar_t* format, ...)
{
    (void)format;
}

void LoggerWarn(const wchar_t* format, ...)
{
    (void)format;
}

void LoggerError(const wchar_t* format, ...)
{
    va_list args;
    va_start(args, format);
    WriteLogEntry(L"ERROR", format, args);
    va_end(args);
}
