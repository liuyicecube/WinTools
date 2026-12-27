// main.c — 程序入口：初始化目录、配置、日志并进入消息循环
#include <windows.h>
#include "AppPath.h"
#include "ConfigStore.h"
#include "DpiSupport.h"
#include "Logger.h"
#include "MainWindow.h"

// 单实例互斥体名称（Local 命名空间：同一用户会话内只允许运行一个实例）
static const wchar_t SingleInstanceMutexName[] = L"Local\\LiuyTools.SingleInstance";

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previousInstance, LPSTR commandLine, int showCommand)
{
    (void)previousInstance;
    (void)commandLine;
    (void)showCommand;

    // 先于配置、日志初始化创建互斥体，避免重复实例读写配置文件
    HANDLE instanceMutex = CreateMutexW(NULL, FALSE, SingleInstanceMutexName);
    if (instanceMutex != NULL && GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(instanceMutex);
        // 已有实例在运行：呼出其窗体后退出本次启动
        MainWindowActivateExisting();
        return 0;
    }

    DpiSupportEnable();

    if (!AppPathInit()) {
        MessageBoxW(NULL, L"无法解析程序所在目录", L"LiuyTools", MB_ICONERROR);
        if (instanceMutex != NULL) {
            CloseHandle(instanceMutex);
        }
        return 1;
    }

    wchar_t configDirectory[MAX_PATH];
    wchar_t configFile[MAX_PATH];
    wchar_t logDirectory[MAX_PATH];
    AppPathGetConfigDirectory(configDirectory, ARRAYSIZE(configDirectory));
    AppPathGetConfigFile(configFile, ARRAYSIZE(configFile));
    AppPathGetLogDirectory(logDirectory, ARRAYSIZE(logDirectory));

    AppPathEnsureDirectory(configDirectory);
    AppPathEnsureDirectory(logDirectory);
    LoggerInit(logDirectory);
    LoggerInfo(L"程序启动，程序目录：%ls", AppPathGetExeDirectory());

    AppConfig config;
    ConfigLoadResult configResult = ConfigLoad(&config, configFile);
    if (configResult == ConfigLoadSuccess) {
        LoggerInfo(L"已加载配置：%ls（停靠=%ls，面板厚度=%d，自动隐藏=%d）",
            configFile, ConfigEdgeToText(config.Edge), config.PanelSize, config.AutoHide);
    } else if (configResult == ConfigLoadMissing) {
        LoggerInfo(L"未找到配置文件，使用默认配置并写入：%ls", configFile);
        if (!ConfigSave(&config, configFile)) {
            LoggerError(L"默认配置写入失败：%ls", configFile);
        }
    } else {
        LoggerError(L"配置文件读取失败，保留原文件不覆盖，本次使用默认配置：%ls", configFile);
    }

    if (!MainWindowCreate(instance, &config)) {
        LoggerError(L"创建主窗体失败");
        MessageBoxW(NULL, L"创建主窗体失败", L"LiuyTools", MB_ICONERROR);
        LoggerShutdown();
        if (instanceMutex != NULL) {
            CloseHandle(instanceMutex);
        }
        return 1;
    }

    MainWindowShow();
    LoggerInfo(L"进入消息循环");

    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }

    LoggerInfo(L"程序退出");
    LoggerShutdown();
    if (instanceMutex != NULL) {
        CloseHandle(instanceMutex);
    }
    // 托盘图标、配置保存等清理已在主窗体销毁时完成；这里直接终止进程，
    // 不再等待 CRT 退出流程、Shell 扩展 DLL 分离回调或后台图标线程，
    // 避免退出时卡顿（仅当 TerminateProcess 意外失败时才走正常返回）。
    TerminateProcess(GetCurrentProcess(), (UINT)message.wParam);
    return (int)message.wParam;
}
