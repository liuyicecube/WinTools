#ifndef MENU_STORE_H
#define MENU_STORE_H

#include <windows.h>

enum {
    MaxMenuCategories = 32,
    MaxMenuShortcuts = 32,
    MenuNameCapacity = 64,
    MenuCommandCapacity = 260,   // 保留用于兼容旧引用
    MenuPathCapacity = 520       // 命令 / 图标路径最大长度（支持长路径）
};

// 二级菜单项：功能快捷方式（名称 + 启动命令）
typedef struct ShortcutItem {
    wchar_t Name[MenuNameCapacity];
    wchar_t Command[MenuPathCapacity];
} ShortcutItem;

// 一级菜单项：名称 + 可选自定义图标路径，点击后展开/折叠其二级快捷方式
typedef struct MenuCategory {
    wchar_t Name[MenuNameCapacity];
    wchar_t IconPath[MenuPathCapacity];   // 空 = 默认首字图标
    ShortcutItem Shortcuts[MaxMenuShortcuts];
    int ShortcutCount;
} MenuCategory;

typedef struct MenuStore {
    MenuCategory Categories[MaxMenuCategories];
    int CategoryCount;
} MenuStore;

typedef enum MenuLoadResult {
    MenuLoadMissing = 0,  // 菜单文件不存在（可安全写入默认菜单）
    MenuLoadSuccess = 1,  // 读取成功
    MenuLoadFailed = 2    // 文件存在但读取失败（禁止覆盖原文件）
} MenuLoadResult;

// 菜单数据存取（配置文件：Config\Menu.ini）
void MenuStoreSetDefaults(MenuStore* store);
MenuLoadResult MenuStoreLoad(MenuStore* store, const wchar_t* filePath);
BOOL MenuStoreSave(const MenuStore* store, const wchar_t* filePath);

BOOL MenuStoreAddCategory(MenuStore* store, const wchar_t* name);
BOOL MenuStoreRemoveCategory(MenuStore* store, int index);
BOOL MenuStoreSetCategoryIcon(MenuStore* store, int index, const wchar_t* iconPath);
BOOL MenuStoreSetCategoryName(MenuStore* store, int index, const wchar_t* name);
BOOL MenuStoreAddShortcut(MenuStore* store, int categoryIndex, const wchar_t* name, const wchar_t* command);
BOOL MenuStoreRemoveShortcut(MenuStore* store, int categoryIndex, int shortcutIndex);
// 拖动排序：把快捷方式从 (fromCategory, fromShortcut) 移动到 toCategory 的 toIndex 位置（移动后的最终下标）
BOOL MenuStoreMoveShortcut(MenuStore* store, int fromCategory, int fromShortcut, int toCategory, int toIndex);
// 拖动排序：把一级菜单（分类及其下全部快捷方式）从 fromIndex 移动到 toIndex 位置（移动后的最终下标）
BOOL MenuStoreMoveCategory(MenuStore* store, int fromIndex, int toIndex);

#endif // MENU_STORE_H
