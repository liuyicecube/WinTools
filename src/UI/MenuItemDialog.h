#ifndef MENU_ITEM_DIALOG_H
#define MENU_ITEM_DIALOG_H

#include <windows.h>
#include "ConfigStore.h"
#include "MenuStore.h"

// 模态输入框：
//   showCommand = TRUE  → 名称 + 命令类别（程序/网址/文件路径）+ 浏览（添加二级快捷方式）
//   showCommand = FALSE → 仅名称；iconBuffer 非空时额外提供菜单图标选择（添加一级菜单）
// styleConfig 用于让弹窗配色与当前界面风格保持一致（可为 NULL）
// 返回 TRUE 表示用户点击了“确定”
BOOL MenuItemDialogShow(HINSTANCE instance, HWND owner, const wchar_t* title, BOOL showCommand,
    wchar_t* nameBuffer, int nameCapacity, wchar_t* commandBuffer, int commandCapacity,
    wchar_t* iconBuffer, int iconCapacity, const AppConfig* styleConfig);

#endif // MENU_ITEM_DIALOG_H
