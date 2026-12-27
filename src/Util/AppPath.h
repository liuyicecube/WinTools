#ifndef APP_PATH_H
#define APP_PATH_H

#include <windows.h>

// 解析程序所在目录，并拼接 Config / Log 等子路径
BOOL AppPathInit(void);
const wchar_t* AppPathGetExeDirectory(void);
BOOL AppPathGetConfigDirectory(wchar_t* buffer, int capacity);
BOOL AppPathGetConfigFile(wchar_t* buffer, int capacity);
BOOL AppPathGetMenuFile(wchar_t* buffer, int capacity);
BOOL AppPathGetLogDirectory(wchar_t* buffer, int capacity);
BOOL AppPathEnsureDirectory(const wchar_t* path);

#endif // APP_PATH_H
