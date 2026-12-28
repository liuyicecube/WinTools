#include "ShortcutResolver.h"
#include "MenuStore.h"
#include <objbase.h>
#include <shlobj.h>
#include <strsafe.h>
#include <wchar.h>

static BOOL HasExtension(const wchar_t* path, const wchar_t* extension)
{
    if (path == NULL || extension == NULL) {
        return FALSE;
    }
    const wchar_t* lastDot = NULL;
    for (const wchar_t* character = path; *character != L'\0'; character++) {
        if (*character == L'\\' || *character == L'/') {
            lastDot = NULL;
        } else if (*character == L'.') {
            lastDot = character;
        }
    }
    return lastDot != NULL && lstrcmpiW(lastDot, extension) == 0;
}

// 读取 .lnk：取目标路径与参数。成功返回 TRUE 并写入 target/arguments
static BOOL ReadShellLink(const wchar_t* lnkPath, wchar_t* target, int targetCapacity,
    wchar_t* arguments, int argumentCapacity)
{
    if (targetCapacity > 0) {
        target[0] = L'\0';
    }
    if (argumentCapacity > 0) {
        arguments[0] = L'\0';
    }

    IShellLinkW* shellLink = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellLink, NULL, CLSCTX_INPROC_SERVER, &IID_IShellLinkW, (void**)&shellLink)) ||
        shellLink == NULL) {
        return FALSE;
    }

    BOOL resolved = FALSE;
    IPersistFile* persistFile = NULL;
    if (SUCCEEDED(shellLink->lpVtbl->QueryInterface(shellLink, &IID_IPersistFile, (void**)&persistFile)) &&
        persistFile != NULL) {
        if (SUCCEEDED(persistFile->lpVtbl->Load(persistFile, lnkPath, STGM_READ))) {
            wchar_t rawTarget[MenuPathCapacity];
            rawTarget[0] = L'\0';
            // 优先取已解析的路径；失败时退回原始路径并手动展开环境变量
            if (SUCCEEDED(shellLink->lpVtbl->GetPath(shellLink, rawTarget, ARRAYSIZE(rawTarget), NULL, 0)) &&
                rawTarget[0] != L'\0') {
                resolved = TRUE;
            } else if (SUCCEEDED(shellLink->lpVtbl->GetPath(shellLink, rawTarget, ARRAYSIZE(rawTarget), NULL, SLGP_RAWPATH)) &&
                rawTarget[0] != L'\0') {
                resolved = TRUE;
            }
            if (resolved) {
                wchar_t expanded[MenuPathCapacity];
                DWORD expandedLength = ExpandEnvironmentStringsW(rawTarget, expanded, ARRAYSIZE(expanded));
                const wchar_t* source = (expandedLength > 0 && expandedLength <= ARRAYSIZE(expanded)) ? expanded : rawTarget;
                StringCchCopyW(target, (size_t)targetCapacity, source);
                if (argumentCapacity > 0 &&
                    FAILED(shellLink->lpVtbl->GetArguments(shellLink, arguments, argumentCapacity))) {
                    arguments[0] = L'\0';
                }
            }
        }
        persistFile->lpVtbl->Release(persistFile);
    }
    shellLink->lpVtbl->Release(shellLink);
    return resolved && target[0] != L'\0';
}

// 读取 .url（Internet 快捷方式）中的 URL=
static BOOL ReadInternetShortcut(const wchar_t* urlPath, wchar_t* output, int capacity)
{
    if (capacity <= 0) {
        return FALSE;
    }
    wchar_t url[MenuPathCapacity];
    url[0] = L'\0';
    GetPrivateProfileStringW(L"InternetShortcut", L"URL", L"", url, ARRAYSIZE(url), urlPath);
    if (url[0] == L'\0') {
        return FALSE;
    }
    StringCchCopyW(output, (size_t)capacity, url);
    return TRUE;
}

// 拼接目标路径与参数：目标路径含空格时加引号，避免命令行被拆分
static void CombineTargetAndArguments(const wchar_t* target, const wchar_t* arguments,
    wchar_t* output, int capacity)
{
    const wchar_t* trimmedArgs = arguments != NULL ? arguments : L"";
    while (*trimmedArgs == L' ' || *trimmedArgs == L'\t') {
        trimmedArgs++;
    }
    int targetEnd = lstrlenW(target);
    while (targetEnd > 0 && (target[targetEnd - 1] == L' ' || target[targetEnd - 1] == L'\t')) {
        targetEnd--;
    }
    BOOL needsQuote = FALSE;
    for (int index = 0; index < targetEnd; index++) {
        if (target[index] == L' ' || target[index] == L'\t') {
            needsQuote = TRUE;
            break;
        }
    }
    if (needsQuote) {
        StringCchPrintfW(output, (size_t)capacity, L"\"%.*ls\"", targetEnd, target);
        if (*trimmedArgs != L'\0') {
            StringCchCatW(output, (size_t)capacity, L" ");
            StringCchCatW(output, (size_t)capacity, trimmedArgs);
        }
    } else if (*trimmedArgs != L'\0') {
        StringCchPrintfW(output, (size_t)capacity, L"%.*ls %ls", targetEnd, target, trimmedArgs);
    } else {
        StringCchPrintfW(output, (size_t)capacity, L"%.*ls", targetEnd, target);
    }
}

// 去掉字符串开头与结尾的空白
static void TrimWhitespaceRange(const wchar_t* text, const wchar_t** begin, const wchar_t** end)
{
    while (*text == L' ' || *text == L'\t') {
        text++;
    }
    const wchar_t* stop = text + lstrlenW(text);
    while (stop > text && (stop[-1] == L' ' || stop[-1] == L'\t')) {
        stop--;
    }
    *begin = text;
    *end = stop;
}

static void CopyRange(const wchar_t* begin, const wchar_t* end, wchar_t* output, int capacity)
{
    if (output == NULL || capacity <= 0) {
        return;
    }
    int length = (int)(end - begin);
    if (length < 0) {
        length = 0;
    }
    if (length > capacity - 1) {
        length = capacity - 1;
    }
    memcpy(output, begin, (size_t)length * sizeof(wchar_t));
    output[length] = L'\0';
}

void SplitCommandForLaunch(const wchar_t* command, wchar_t* file, int fileCapacity,
    wchar_t* parameters, int parameterCapacity)
{
    if (file != NULL && fileCapacity > 0) {
        file[0] = L'\0';
    }
    if (parameters != NULL && parameterCapacity > 0) {
        parameters[0] = L'\0';
    }
    if (command == NULL || file == NULL || fileCapacity <= 0) {
        return;
    }

    const wchar_t* start = command;
    while (*start == L' ' || *start == L'\t') {
        start++;
    }
    if (*start == L'\0') {
        return;
    }

    // 展开环境变量（如 %windir%\...），与资源管理器解析命令的行为一致
    wchar_t expanded[MenuPathCapacity];
    DWORD expandedLength = ExpandEnvironmentStringsW(start, expanded, ARRAYSIZE(expanded));
    const wchar_t* text = (expandedLength > 0 && expandedLength <= ARRAYSIZE(expanded)) ? expanded : start;

    const wchar_t* argsBegin = NULL;

    if (text[0] == L'"') {
        // 带引号：引号内容为文件路径，之后的部分为参数
        const wchar_t* pathBegin = text + 1;
        const wchar_t* pathEnd = pathBegin;
        while (*pathEnd != L'\0' && *pathEnd != L'"') {
            pathEnd++;
        }
        CopyRange(pathBegin, pathEnd, file, fileCapacity);
        argsBegin = (*pathEnd == L'"') ? pathEnd + 1 : pathEnd;
    } else {
        const wchar_t* trimmedBegin = NULL;
        const wchar_t* trimmedEnd = NULL;
        TrimWhitespaceRange(text, &trimmedBegin, &trimmedEnd);
        int length = (int)(trimmedEnd - trimmedBegin);

        if (length > 0 && wcsstr(trimmedBegin, L"://") != NULL) {
            // 网址整体作为 lpFile，不拆分
            CopyRange(trimmedBegin, trimmedEnd, file, fileCapacity);
            argsBegin = trimmedEnd;
        } else {
            wchar_t candidate[MenuPathCapacity];
            int candidateLength = length < (int)ARRAYSIZE(candidate) - 1 ? length : (int)ARRAYSIZE(candidate) - 1;
            memcpy(candidate, trimmedBegin, (size_t)candidateLength * sizeof(wchar_t));
            candidate[candidateLength] = L'\0';

            // 整串本身是一个已存在的文件/文件夹（路径不含空格，或整段就是含空格路径且无参数）
            BOOL wholeIsPath = length > 0 && GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES;
            int bestEnd = -1; // 最长的一个"已存在的路径前缀"结束位置
            if (!wholeIsPath && length > 0) {
                // 未加引号且带参数：从左到右在空白处尝试截取存在的路径，取最长命中
                for (int cut = 1; cut < length; cut++) {
                    wchar_t character = trimmedBegin[cut];
                    if (character != L' ' && character != L'\t') {
                        continue;
                    }
                    int prefixLength = cut;
                    while (prefixLength > 0 &&
                           (trimmedBegin[prefixLength - 1] == L' ' || trimmedBegin[prefixLength - 1] == L'\t')) {
                        prefixLength--;
                    }
                    if (prefixLength <= 0 || prefixLength > (int)ARRAYSIZE(candidate) - 1) {
                        continue;
                    }
                    memcpy(candidate, trimmedBegin, (size_t)prefixLength * sizeof(wchar_t));
                    candidate[prefixLength] = L'\0';
                    if (GetFileAttributesW(candidate) != INVALID_FILE_ATTRIBUTES) {
                        bestEnd = cut;
                    }
                }
            }

            int fileEnd = length;
            if (wholeIsPath) {
                // 整串即路径，无参数
            } else if (bestEnd >= 0) {
                fileEnd = bestEnd;
            } else {
                // 找不到已存在的路径前缀：按第一个空白拆分（如 notepad C:\a.txt）
                fileEnd = 0;
                while (fileEnd < length && trimmedBegin[fileEnd] != L' ' && trimmedBegin[fileEnd] != L'\t') {
                    fileEnd++;
                }
            }
            CopyRange(trimmedBegin, trimmedBegin + fileEnd, file, fileCapacity);
            argsBegin = trimmedBegin + fileEnd;
        }
    }

    // 参数去掉前导空白后原样传给 lpParameters（保留参数内部引号）
    while (*argsBegin == L' ' || *argsBegin == L'\t') {
        argsBegin++;
    }
    if (parameters != NULL && parameterCapacity > 0) {
        StringCchCopyW(parameters, (size_t)parameterCapacity, argsBegin);
    }
}

void ResolveShortcutPath(const wchar_t* path, wchar_t* output, int capacity)
{
    if (output == NULL || capacity <= 0) {
        return;
    }
    output[0] = L'\0';
    if (path == NULL || path[0] == L'\0') {
        return;
    }
    if (!HasExtension(path, L".lnk") && !HasExtension(path, L".url")) {
        StringCchCopyW(output, (size_t)capacity, path);
        return;
    }

    HRESULT initResult = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    BOOL comInitialized = SUCCEEDED(initResult);

    wchar_t current[MenuPathCapacity];
    StringCchCopyW(current, ARRAYSIZE(current), path);
    wchar_t resolved[MenuPathCapacity];
    resolved[0] = L'\0';

    // 最多追随 3 层（以防快捷方式指向另一个快捷方式）
    for (int depth = 0; depth < 3; depth++) {
        if (HasExtension(current, L".url")) {
            if (!ReadInternetShortcut(current, resolved, ARRAYSIZE(resolved))) {
                break;
            }
            StringCchCopyW(current, ARRAYSIZE(current), resolved);
            break;
        }
        if (!HasExtension(current, L".lnk")) {
            break;
        }
        wchar_t target[MenuPathCapacity];
        wchar_t arguments[MenuPathCapacity];
        if (!ReadShellLink(current, target, ARRAYSIZE(target), arguments, ARRAYSIZE(arguments))) {
            break;
        }
        CombineTargetAndArguments(target, arguments, resolved, ARRAYSIZE(resolved));
        if (resolved[0] == L'\0') {
            break;
        }
        StringCchCopyW(current, ARRAYSIZE(current), target);
    }

    if (comInitialized) {
        CoUninitialize();
    }

    if (resolved[0] != L'\0') {
        StringCchCopyW(output, (size_t)capacity, resolved);
    } else {
        StringCchCopyW(output, (size_t)capacity, path);
    }
}
