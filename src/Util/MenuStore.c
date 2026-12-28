#include "MenuStore.h"
#include <strsafe.h>
#include <wchar.h>
#include <string.h>
#include <stdlib.h>

static const wchar_t RootSection[] = L"Menu";

// 去除首尾空白，并过滤会影响 INI 存储的分隔符 '|' 与换行符
static void CopySanitized(wchar_t* destination, int capacity, const wchar_t* source)
{
    if (destination == NULL || capacity <= 0) {
        return;
    }
    destination[0] = L'\0';
    if (source == NULL) {
        return;
    }

    int length = 0;
    for (const wchar_t* character = source; *character != L'\0' && length < capacity - 1; character++) {
        if (*character == L'|' || *character == L'\r' || *character == L'\n') {
            continue;
        }
        destination[length++] = *character;
    }
    destination[length] = L'\0';

    int start = 0;
    while (destination[start] == L' ' || destination[start] == L'\t') {
        start++;
    }
    int end = length;
    while (end > start && (destination[end - 1] == L' ' || destination[end - 1] == L'\t')) {
        end--;
    }
    int finalLength = end - start;
    if (start > 0 && finalLength > 0) {
        memmove(destination, destination + start, (size_t)finalLength * sizeof(wchar_t));
    }
    destination[finalLength] = L'\0';
}

static BOOL AddShortcutToCategory(MenuCategory* category, const wchar_t* name, const wchar_t* command)
{
    if (category == NULL || category->ShortcutCount >= MaxMenuShortcuts) {
        return FALSE;
    }
    ShortcutItem item;
    ZeroMemory(&item, sizeof(item));
    CopySanitized(item.Name, ARRAYSIZE(item.Name), name);
    if (item.Name[0] == L'\0') {
        return FALSE;
    }
    CopySanitized(item.Command, ARRAYSIZE(item.Command), command);
    category->Shortcuts[category->ShortcutCount++] = item;
    return TRUE;
}

void MenuStoreSetDefaults(MenuStore* store)
{
    if (store == NULL) {
        return;
    }
    ZeroMemory(store, sizeof(*store));

    MenuStoreAddCategory(store, L"常用工具");
    MenuStoreAddCategory(store, L"系统工具");
    MenuStoreAddCategory(store, L"网络");

    if (store->CategoryCount > 0) {
        MenuStoreAddShortcut(store, 0, L"记事本", L"notepad.exe");
        MenuStoreAddShortcut(store, 0, L"计算器", L"calc.exe");
        MenuStoreAddShortcut(store, 0, L"画图", L"mspaint.exe");
    }
    if (store->CategoryCount > 1) {
        MenuStoreAddShortcut(store, 1, L"命令提示符", L"cmd.exe");
        MenuStoreAddShortcut(store, 1, L"PowerShell", L"powershell.exe");
        MenuStoreAddShortcut(store, 1, L"任务管理器", L"taskmgr.exe");
    }
    if (store->CategoryCount > 2) {
        MenuStoreAddShortcut(store, 2, L"百度", L"https://www.baidu.com");
    }
}

BOOL MenuStoreAddCategory(MenuStore* store, const wchar_t* name)
{
    if (store == NULL || store->CategoryCount >= MaxMenuCategories) {
        return FALSE;
    }
    MenuCategory category;
    ZeroMemory(&category, sizeof(category));
    CopySanitized(category.Name, ARRAYSIZE(category.Name), name);
    if (category.Name[0] == L'\0') {
        return FALSE;
    }
    store->Categories[store->CategoryCount++] = category;
    return TRUE;
}

BOOL MenuStoreRemoveCategory(MenuStore* store, int index)
{
    if (store == NULL || index < 0 || index >= store->CategoryCount) {
        return FALSE;
    }
    for (int current = index; current < store->CategoryCount - 1; current++) {
        store->Categories[current] = store->Categories[current + 1];
    }
    store->CategoryCount--;
    ZeroMemory(&store->Categories[store->CategoryCount], sizeof(MenuCategory));
    return TRUE;
}

BOOL MenuStoreSetCategoryIcon(MenuStore* store, int index, const wchar_t* iconPath)
{
    if (store == NULL || index < 0 || index >= store->CategoryCount) {
        return FALSE;
    }
    CopySanitized(store->Categories[index].IconPath, ARRAYSIZE(store->Categories[index].IconPath), iconPath);
    return TRUE;
}

BOOL MenuStoreSetCategoryName(MenuStore* store, int index, const wchar_t* name)
{
    if (store == NULL || index < 0 || index >= store->CategoryCount) {
        return FALSE;
    }
    wchar_t cleanName[MenuNameCapacity];
    CopySanitized(cleanName, ARRAYSIZE(cleanName), name);
    if (cleanName[0] == L'\0') {
        return FALSE;
    }
    StringCchCopyW(store->Categories[index].Name, ARRAYSIZE(store->Categories[index].Name), cleanName);
    return TRUE;
}

BOOL MenuStoreAddShortcut(MenuStore* store, int categoryIndex, const wchar_t* name, const wchar_t* command)
{
    if (store == NULL || categoryIndex < 0 || categoryIndex >= store->CategoryCount) {
        return FALSE;
    }
    return AddShortcutToCategory(&store->Categories[categoryIndex], name, command);
}

BOOL MenuStoreRemoveShortcut(MenuStore* store, int categoryIndex, int shortcutIndex)
{
    if (store == NULL || categoryIndex < 0 || categoryIndex >= store->CategoryCount) {
        return FALSE;
    }
    MenuCategory* category = &store->Categories[categoryIndex];
    if (shortcutIndex < 0 || shortcutIndex >= category->ShortcutCount) {
        return FALSE;
    }
    for (int current = shortcutIndex; current < category->ShortcutCount - 1; current++) {
        category->Shortcuts[current] = category->Shortcuts[current + 1];
    }
    category->ShortcutCount--;
    ZeroMemory(&category->Shortcuts[category->ShortcutCount], sizeof(ShortcutItem));
    return TRUE;
}

BOOL MenuStoreMoveShortcut(MenuStore* store, int fromCategory, int fromShortcut, int toCategory, int toIndex)
{
    if (store == NULL ||
        fromCategory < 0 || fromCategory >= store->CategoryCount ||
        toCategory < 0 || toCategory >= store->CategoryCount) {
        return FALSE;
    }
    MenuCategory* source = &store->Categories[fromCategory];
    MenuCategory* destination = &store->Categories[toCategory];
    if (fromShortcut < 0 || fromShortcut >= source->ShortcutCount) {
        return FALSE;
    }
    if (fromCategory != toCategory && destination->ShortcutCount >= MaxMenuShortcuts) {
        return FALSE;
    }

    ShortcutItem item = source->Shortcuts[fromShortcut];
    for (int current = fromShortcut; current < source->ShortcutCount - 1; current++) {
        source->Shortcuts[current] = source->Shortcuts[current + 1];
    }
    source->ShortcutCount--;
    ZeroMemory(&source->Shortcuts[source->ShortcutCount], sizeof(ShortcutItem));

    if (toIndex < 0) {
        toIndex = 0;
    }
    if (toIndex > destination->ShortcutCount) {
        toIndex = destination->ShortcutCount;
    }
    for (int current = destination->ShortcutCount; current > toIndex; current--) {
        destination->Shortcuts[current] = destination->Shortcuts[current - 1];
    }
    destination->Shortcuts[toIndex] = item;
    destination->ShortcutCount++;
    return TRUE;
}

BOOL MenuStoreMoveCategory(MenuStore* store, int fromIndex, int toIndex)
{
    if (store == NULL || fromIndex < 0 || fromIndex >= store->CategoryCount) {
        return FALSE;
    }
    if (toIndex < 0) {
        toIndex = 0;
    }
    if (toIndex >= store->CategoryCount) {
        toIndex = store->CategoryCount - 1;
    }
    if (fromIndex == toIndex) {
        return TRUE;
    }
    MenuCategory moved = store->Categories[fromIndex];
    if (fromIndex < toIndex) {
        for (int current = fromIndex; current < toIndex; current++) {
            store->Categories[current] = store->Categories[current + 1];
        }
    } else {
        for (int current = fromIndex; current > toIndex; current--) {
            store->Categories[current] = store->Categories[current - 1];
        }
    }
    store->Categories[toIndex] = moved;
    return TRUE;
}

typedef struct WideBuffer {
    wchar_t* Data;
    int Length;
    int Capacity;
} WideBuffer;

static BOOL WideBufferAppend(WideBuffer* buffer, const wchar_t* text)
{
    int textLength = lstrlenW(text);
    int required = buffer->Length + textLength + 1;
    if (required > buffer->Capacity) {
        int newCapacity = buffer->Capacity > 0 ? buffer->Capacity : 1024;
        while (newCapacity < required) {
            newCapacity *= 2;
        }
        wchar_t* newData;
        if (buffer->Data == NULL) {
            newData = (wchar_t*)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)newCapacity * sizeof(wchar_t));
        } else {
            newData = (wchar_t*)HeapReAlloc(GetProcessHeap(), 0, buffer->Data, (SIZE_T)newCapacity * sizeof(wchar_t));
        }
        if (newData == NULL) {
            return FALSE;
        }
        buffer->Data = newData;
        buffer->Capacity = newCapacity;
    }
    memcpy(buffer->Data + buffer->Length, text, (size_t)(textLength + 1) * sizeof(wchar_t));
    buffer->Length += textLength;
    return TRUE;
}

static BOOL WideBufferAppendLine(WideBuffer* buffer, const wchar_t* text)
{
    return WideBufferAppend(buffer, text) && WideBufferAppend(buffer, L"\r\n");
}

static void TrimTextInPlace(wchar_t* text)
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
    while (end > start && (text[end - 1] == L' ' || text[end - 1] == L'\t')) {
        end--;
    }
    int newLength = end - start;
    if (start > 0 && newLength > 0) {
        memmove(text, text + start, (size_t)newLength * sizeof(wchar_t));
    }
    text[newLength] = L'\0';
}

// 读取菜单文件：支持 UTF-8（新建/新版）、UTF-16LE 与旧版 ANSI(GBK)
static wchar_t* ReadMenuFileText(const wchar_t* filePath)
{
    HANDLE file = CreateFileW(filePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        return NULL;
    }
    LARGE_INTEGER fileSize;
    if (!GetFileSizeEx(file, &fileSize) || fileSize.QuadPart <= 0 || fileSize.QuadPart > 4 * 1024 * 1024) {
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
        }
    }
    HeapFree(GetProcessHeap(), 0, bytes);
    return wide;
}

MenuLoadResult MenuStoreLoad(MenuStore* store, const wchar_t* filePath)
{
    if (store == NULL || filePath == NULL) {
        return MenuLoadFailed;
    }
    ZeroMemory(store, sizeof(*store));

    DWORD attributes = GetFileAttributesW(filePath);
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) {
            return MenuLoadMissing;
        }
        return MenuLoadFailed;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        return MenuLoadFailed;
    }

    wchar_t* text = ReadMenuFileText(filePath);
    if (text == NULL) {
        return MenuLoadFailed;
    }

    typedef wchar_t RootValueText[MenuNameCapacity + MenuPathCapacity + 4];
    RootValueText* rootValues = (RootValueText*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
        sizeof(RootValueText) * MaxMenuCategories);
    MenuCategory* tempCategories = (MenuCategory*)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY,
        sizeof(MenuCategory) * MaxMenuCategories);
    if (rootValues == NULL || tempCategories == NULL) {
        if (rootValues != NULL) {
            HeapFree(GetProcessHeap(), 0, rootValues);
        }
        if (tempCategories != NULL) {
            HeapFree(GetProcessHeap(), 0, tempCategories);
        }
        HeapFree(GetProcessHeap(), 0, text);
        return MenuLoadFailed;
    }

    int rootCount = 0;
    int currentSection = -2; // -2 无, -1 [Menu], >=0 [CategoryN]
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

        TrimTextInPlace(lineStart);
        if (lineStart[0] == L'\0' || lineStart[0] == L';' || lineStart[0] == L'#') {
            continue;
        }
        if (lineStart[0] == L'[') {
            wchar_t* closeBracket = wcschr(lineStart, L']');
            if (closeBracket != NULL) {
                *closeBracket = L'\0';
            }
            if (lstrcmpiW(lineStart + 1, RootSection) == 0) {
                currentSection = -1;
            } else if (wcsncmp(lineStart + 1, L"Category", 8) == 0) {
                int sectionIndex = (int)wcstol(lineStart + 9, NULL, 10);
                currentSection = (sectionIndex >= 1 && sectionIndex <= MaxMenuCategories) ? sectionIndex - 1 : -2;
            } else {
                currentSection = -2;
            }
            continue;
        }

        wchar_t* equals = wcschr(lineStart, L'=');
        if (equals == NULL) {
            continue;
        }
        *equals = L'\0';
        wchar_t* key = lineStart;
        wchar_t* value = equals + 1;
        TrimTextInPlace(key);
        TrimTextInPlace(value);

        if (currentSection == -1) {
            if (lstrcmpiW(key, L"Count") == 0) {
                rootCount = (int)wcstol(value, NULL, 10);
                if (rootCount < 0) {
                    rootCount = 0;
                }
                if (rootCount > MaxMenuCategories) {
                    rootCount = MaxMenuCategories;
                }
            } else if (wcsncmp(key, L"Item", 4) == 0) {
                int itemIndex = (int)wcstol(key + 4, NULL, 10);
                if (itemIndex >= 1 && itemIndex <= MaxMenuCategories) {
                    StringCchCopyW(rootValues[itemIndex - 1], MenuNameCapacity + MenuPathCapacity + 4, value);
                }
            }
        } else if (currentSection >= 0) {
            if (wcsncmp(key, L"Item", 4) == 0) {
                int shortcutIndex = (int)wcstol(key + 4, NULL, 10);
                if (shortcutIndex >= 1 && shortcutIndex <= MaxMenuShortcuts) {
                    const wchar_t* commandText = L"";
                    wchar_t* separator = wcschr(value, L'|');
                    if (separator != NULL) {
                        *separator = L'\0';
                        commandText = separator + 1;
                    }
                    AddShortcutToCategory(&tempCategories[currentSection], value, commandText);
                }
            }
        }
    }

    for (int index = 0; index < rootCount; index++) {
        wchar_t* rawText = rootValues[index];
        if (rawText[0] == L'\0') {
            continue;
        }
        // 格式：名称|图标路径（图标路径可省略）
        const wchar_t* iconText = L"";
        wchar_t* separator = wcschr(rawText, L'|');
        if (separator != NULL) {
            *separator = L'\0';
            iconText = separator + 1;
        }

        MenuCategory category = tempCategories[index];
        ZeroMemory(category.Name, sizeof(category.Name));
        ZeroMemory(category.IconPath, sizeof(category.IconPath));
        CopySanitized(category.Name, ARRAYSIZE(category.Name), rawText);
        if (category.Name[0] == L'\0') {
            continue;
        }
        // 兼容旧版格式：第二段若是网址（含 "://"）则忽略，不作为图标路径
        if (iconText[0] != L'\0' && wcsstr(iconText, L"://") == NULL) {
            CopySanitized(category.IconPath, ARRAYSIZE(category.IconPath), iconText);
        }
        store->Categories[store->CategoryCount++] = category;
    }

    HeapFree(GetProcessHeap(), 0, rootValues);
    HeapFree(GetProcessHeap(), 0, tempCategories);
    HeapFree(GetProcessHeap(), 0, text);
    return MenuLoadSuccess;
}

BOOL MenuStoreSave(const MenuStore* store, const wchar_t* filePath)
{
    if (store == NULL || filePath == NULL) {
        return FALSE;
    }

    WideBuffer buffer = { 0 };
    wchar_t line[MenuPathCapacity + MenuNameCapacity + 64];
    BOOL success = TRUE;

    success = WideBufferAppendLine(&buffer, L"[Menu]") && success;
    StringCchPrintfW(line, ARRAYSIZE(line), L"Count=%d", store->CategoryCount);
    success = WideBufferAppendLine(&buffer, line) && success;

    for (int index = 0; index < store->CategoryCount; index++) {
        const MenuCategory* category = &store->Categories[index];
        if (category->IconPath[0] != L'\0') {
            StringCchPrintfW(line, ARRAYSIZE(line), L"Item%d=%ls|%ls", index + 1, category->Name, category->IconPath);
        } else {
            StringCchPrintfW(line, ARRAYSIZE(line), L"Item%d=%ls", index + 1, category->Name);
        }
        success = WideBufferAppendLine(&buffer, line) && success;
    }

    for (int index = 0; index < store->CategoryCount; index++) {
        const MenuCategory* category = &store->Categories[index];
        StringCchPrintfW(line, ARRAYSIZE(line), L"[Category%d]", index + 1);
        success = WideBufferAppendLine(&buffer, line) && success;
        StringCchPrintfW(line, ARRAYSIZE(line), L"Count=%d", category->ShortcutCount);
        success = WideBufferAppendLine(&buffer, line) && success;
        for (int shortcutIndex = 0; shortcutIndex < category->ShortcutCount; shortcutIndex++) {
            StringCchPrintfW(line, ARRAYSIZE(line), L"Item%d=%ls|%ls", shortcutIndex + 1,
                category->Shortcuts[shortcutIndex].Name, category->Shortcuts[shortcutIndex].Command);
            success = WideBufferAppendLine(&buffer, line) && success;
        }
    }

    if (!success || buffer.Data == NULL) {
        if (buffer.Data != NULL) {
            HeapFree(GetProcessHeap(), 0, buffer.Data);
        }
        return FALSE;
    }

    // 以 UTF-8（带 BOM）保存，确保名称/路径中的任意 Unicode 字符（如 ®、emoji）不会因 ANSI 编码丢失
    int utf8Length = WideCharToMultiByte(CP_UTF8, 0, buffer.Data, buffer.Length, NULL, 0, NULL, NULL);
    if (utf8Length <= 0) {
        HeapFree(GetProcessHeap(), 0, buffer.Data);
        return FALSE;
    }
    BYTE* utf8 = (BYTE*)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)utf8Length + 3);
    if (utf8 == NULL) {
        HeapFree(GetProcessHeap(), 0, buffer.Data);
        return FALSE;
    }
    utf8[0] = 0xEF;
    utf8[1] = 0xBB;
    utf8[2] = 0xBF;
    WideCharToMultiByte(CP_UTF8, 0, buffer.Data, buffer.Length, (char*)(utf8 + 3), utf8Length, NULL, NULL);
    HeapFree(GetProcessHeap(), 0, buffer.Data);

    DWORD totalBytes = (DWORD)(utf8Length + 3);

    // 原子写入：先写临时文件，再替换目标文件。
    // 不强制 FlushFileBuffers / MOVEFILE_WRITE_THROUGH：拖动排序松手即保存，
    // 同步等待磁盘刷写会在慢盘或安全软件扫描时造成明显卡顿，交给系统写回缓存即可。
    wchar_t tempPath[MAX_PATH * 2];
    if (FAILED(StringCchPrintfW(tempPath, ARRAYSIZE(tempPath), L"%ls.tmp", filePath))) {
        HeapFree(GetProcessHeap(), 0, utf8);
        return FALSE;
    }
    DeleteFileW(tempPath);
    BOOL writtenOk = FALSE;
    HANDLE file = CreateFileW(tempPath, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        writtenOk = WriteFile(file, utf8, totalBytes, &written, NULL) && written == totalBytes;
        CloseHandle(file);
    }
    HeapFree(GetProcessHeap(), 0, utf8);
    if (!writtenOk) {
        DeleteFileW(tempPath);
        return FALSE;
    }
    if (!MoveFileExW(tempPath, filePath, MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(tempPath);
        return FALSE;
    }
    return TRUE;
}
