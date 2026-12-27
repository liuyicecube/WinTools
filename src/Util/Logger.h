#ifndef LOGGER_H
#define LOGGER_H

#include <windows.h>

// 日志写入 Log 目录下的 年-月-日.log（UTF-8 编码）
// 仅记录程序错误日志（ERROR）；INFO/WARN 保留接口但不再写入
BOOL LoggerInit(const wchar_t* logDirectory);
void LoggerShutdown(void);
void LoggerInfo(const wchar_t* format, ...);
void LoggerWarn(const wchar_t* format, ...);
void LoggerError(const wchar_t* format, ...);

#endif // LOGGER_H
