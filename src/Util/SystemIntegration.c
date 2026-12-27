#include "SystemIntegration.h"
#include <objbase.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <shlguid.h>
#include <strsafe.h>
#include <wchar.h>

static const wchar_t AutoRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t AutoRunValueName[] = L"LiuyTools";
static const wchar_t ShortcutFileName[] = L"LiuyTools.lnk";

static void QuoteExePath(const wchar_t* exePath, wchar_t* buffer, int capacity)
{
    StringCchPrintfW(buffer, (size_t)capacity, L"\"%ls\"", exePath);
}

AutoStartState SystemIntegrationQueryAutoStart(const wchar_t* exePath)
{
    if (exePath == NULL || exePath[0] == L'\0') {
        return AutoStartNotSet;
    }
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, AutoRunKeyPath, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return AutoStartNotSet;
    }
    wchar_t value[MAX_PATH * 2];
    ZeroMemory(value, sizeof(value));
    DWORD size = (DWORD)((ARRAYSIZE(value) - 1) * sizeof(wchar_t));
    DWORD type = 0;
    LONG result = RegQueryValueExW(key, AutoRunValueName, NULL, &type, (LPBYTE)value, &size);
    RegCloseKey(key);
    if (result == ERROR_FILE_NOT_FOUND) {
        return AutoStartNotSet;
    }
    if (result != ERROR_SUCCESS || type != REG_SZ) {
        return AutoStartNotSet;
    }
    value[ARRAYSIZE(value) - 1] = L'\0';

    wchar_t quoted[MAX_PATH + 4];
    QuoteExePath(exePath, quoted, ARRAYSIZE(quoted));
    if (lstrcmpiW(value, quoted) == 0 || lstrcmpiW(value, exePath) == 0) {
        return AutoStartMatches;
    }
    return AutoStartOtherPath;
}

BOOL SystemIntegrationIsAutoStartEnabled(const wchar_t* exePath)
{
    return SystemIntegrationQueryAutoStart(exePath) == AutoStartMatches;
}

BOOL SystemIntegrationSetAutoStart(const wchar_t* exePath, BOOL enable)
{
    if (exePath == NULL || exePath[0] == L'\0') {
        return FALSE;
    }
    HKEY key = NULL;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, AutoRunKeyPath, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) != ERROR_SUCCESS) {
        return FALSE;
    }
    LONG result;
    if (enable) {
        wchar_t quoted[MAX_PATH + 4];
        QuoteExePath(exePath, quoted, ARRAYSIZE(quoted));
        DWORD bytes = (DWORD)((lstrlenW(quoted) + 1) * sizeof(wchar_t));
        result = RegSetValueExW(key, AutoRunValueName, 0, REG_SZ, (const BYTE*)quoted, bytes);
        RegCloseKey(key);
        return result == ERROR_SUCCESS;
    }
    result = RegDeleteValueW(key, AutoRunValueName);
    RegCloseKey(key);
    return result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND;
}

static BOOL GetShortcutPath(wchar_t* buffer, int capacity)
{
    wchar_t desktopPath[MAX_PATH];
    desktopPath[0] = L'\0';
    if (SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, SHGFP_TYPE_CURRENT, desktopPath) != S_OK) {
        return FALSE;
    }
    return SUCCEEDED(StringCchPrintfW(buffer, (size_t)capacity, L"%ls\\%ls", desktopPath, ShortcutFileName));
}

BOOL SystemIntegrationIsDesktopShortcutEnabled(const wchar_t* exePath)
{
    (void)exePath;
    wchar_t shortcutPath[MAX_PATH];
    if (!GetShortcutPath(shortcutPath, ARRAYSIZE(shortcutPath))) {
        return FALSE;
    }
    return GetFileAttributesW(shortcutPath) != INVALID_FILE_ATTRIBUTES;
}

BOOL SystemIntegrationSetDesktopShortcut(const wchar_t* exePath, BOOL enable)
{
    if (exePath == NULL || exePath[0] == L'\0') {
        return FALSE;
    }
    wchar_t shortcutPath[MAX_PATH];
    if (!GetShortcutPath(shortcutPath, ARRAYSIZE(shortcutPath))) {
        return FALSE;
    }

    if (!enable) {
        if (DeleteFileW(shortcutPath)) {
            return TRUE;
        }
        return GetLastError() == ERROR_FILE_NOT_FOUND;
    }

    HRESULT initResult = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    BOOL needUninitialize = SUCCEEDED(initResult);
    if (FAILED(initResult) && initResult != RPC_E_CHANGED_MODE) {
        return FALSE;
    }

    BOOL success = FALSE;
    IShellLinkW* shellLink = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void**)&shellLink);
    if (SUCCEEDED(hr) && shellLink != NULL) {
        shellLink->lpVtbl->SetPath(shellLink, exePath);
        shellLink->lpVtbl->SetDescription(shellLink, L"LiuyTools 抽屉菜单");
        shellLink->lpVtbl->SetIconLocation(shellLink, exePath, 0);

        wchar_t workDirectory[MAX_PATH];
        StringCchCopyW(workDirectory, ARRAYSIZE(workDirectory), exePath);
        wchar_t* lastSlash = wcsrchr(workDirectory, L'\\');
        if (lastSlash != NULL) {
            *lastSlash = L'\0';
            shellLink->lpVtbl->SetWorkingDirectory(shellLink, workDirectory);
        }

        IPersistFile* persistFile = NULL;
        hr = shellLink->lpVtbl->QueryInterface(shellLink, &IID_IPersistFile, (void**)&persistFile);
        if (SUCCEEDED(hr) && persistFile != NULL) {
            hr = persistFile->lpVtbl->Save(persistFile, shortcutPath, TRUE);
            success = SUCCEEDED(hr);
            persistFile->lpVtbl->Release(persistFile);
        }
        shellLink->lpVtbl->Release(shellLink);
    }

    if (needUninitialize) {
        CoUninitialize();
    }
    return success;
}
