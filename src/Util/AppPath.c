#include "AppPath.h"
#include <strsafe.h>

static wchar_t ExeDirectoryPath[MAX_PATH];
static BOOL AppPathReady;

BOOL AppPathInit(void)
{
    DWORD length = GetModuleFileNameW(NULL, ExeDirectoryPath, (DWORD)ARRAYSIZE(ExeDirectoryPath));
    if (length == 0 || length >= (DWORD)ARRAYSIZE(ExeDirectoryPath)) {
        return FALSE;
    }

    wchar_t* lastSlash = NULL;
    for (DWORD index = 0; index < length; index++) {
        if (ExeDirectoryPath[index] == L'\\' || ExeDirectoryPath[index] == L'/') {
            lastSlash = &ExeDirectoryPath[index];
        }
    }

    if (lastSlash != NULL) {
        *lastSlash = L'\0';
    } else {
        StringCchCopyW(ExeDirectoryPath, ARRAYSIZE(ExeDirectoryPath), L".");
    }

    AppPathReady = TRUE;
    return TRUE;
}

const wchar_t* AppPathGetExeDirectory(void)
{
    return ExeDirectoryPath;
}

static BOOL FormatSubPath(wchar_t* buffer, int capacity, const wchar_t* suffix)
{
    if (!AppPathReady || buffer == NULL || capacity <= 0) {
        return FALSE;
    }
    return SUCCEEDED(StringCchPrintfW(buffer, (size_t)capacity, L"%ls\\%ls", ExeDirectoryPath, suffix));
}

BOOL AppPathGetConfigDirectory(wchar_t* buffer, int capacity)
{
    return FormatSubPath(buffer, capacity, L"Config");
}

BOOL AppPathGetConfigFile(wchar_t* buffer, int capacity)
{
    return FormatSubPath(buffer, capacity, L"Config\\Config.ini");
}

BOOL AppPathGetMenuFile(wchar_t* buffer, int capacity)
{
    return FormatSubPath(buffer, capacity, L"Config\\Menu.ini");
}

BOOL AppPathGetLogDirectory(wchar_t* buffer, int capacity)
{
    return FormatSubPath(buffer, capacity, L"Log");
}

BOOL AppPathEnsureDirectory(const wchar_t* path)
{
    if (path == NULL || path[0] == L'\0') {
        return FALSE;
    }
    if (CreateDirectoryW(path, NULL)) {
        return TRUE;
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        DWORD attributes = GetFileAttributesW(path);
        return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    }
    return FALSE;
}
