# 架构说明

本文档说明 LiuyTools 的技术栈、模块划分、启动流程与关键设计决策，帮助贡献者快速理解代码。

## 技术栈

| 项目 | 说明 |
| --- | --- |
| 语言 | C（C23 标准，`CMAKE_C_EXTENSIONS OFF`） |
| 平台 | Windows 桌面（Win32 API，`UNICODE` / `_UNICODE`，目标 `_WIN32_WINNT=0x0601`） |
| 图形界面 | 纯 Win32 GDI 自绘，不依赖任何 UI 框架 |
| 构建 | CMake ≥ 3.20 + MinGW-w64 GCC + MinGW Makefiles |
| 链接 | 静态链接 C 运行时（`-static -static-libgcc`） |
| 系统库 | `user32`、`gdi32`、`shell32`、`comdlg32`、`advapi32`、`ole32`、`uuid` |

整个程序是单进程、单主窗口、标准 Win32 消息循环架构，没有第三方依赖。

## 模块划分

```
src/
├─ main.c                    程序入口
├─ UI/
│  ├─ MainWindow.c/.h        主窗体（核心，约占 3/4 代码量）
│  ├─ MenuItemDialog.c/.h    添加 / 重命名对话框
│  └─ SettingsWindow.c/.h    设置窗体
└─ Util/
   ├─ AppPath.c/.h           路径解析
   ├─ ConfigStore.c/.h       Config.ini 存取
   ├─ MenuStore.c/.h         Menu.ini 存取
   ├─ SystemIntegration.c/.h 开机启动 / 桌面快捷方式
   ├─ ThemePalette.c/.h      主题调色板
   ├─ DpiSupport.c/.h        DPI 感知
   └─ Logger.c/.h            错误日志
```

### 入口层

- **`main.c`**
  1. `DpiSupportEnable()` 开启 DPI 感知（须在创建任何窗口之前）
  2. `AppPathInit()` 解析程序所在目录
  3. 确保 `Config\`、`Log\` 目录存在，`LoggerInit()` 初始化日志并清理过期日志
  4. `ConfigLoad()` 加载 `Config.ini`：
     - 不存在 → 使用默认值并写入
     - 存在但读取失败 → 保留原文件不覆盖，本次使用默认值
  5. `MainWindowCreate()` 创建主窗体并 `MainWindowShow()` 显示
  6. 进入 `GetMessageW` 消息循环，退出时 `LoggerShutdown()`

### UI 层

- **`MainWindow.c/.h`** — 主窗体
  - 可停靠、可自动收起、带滑入滑出动画的侧边栏窗口
  - 标题栏（拖动、图钉按钮、添加按钮）、菜单卡片列表、快捷方式行、抽屉把手均由 GDI 自绘
  - 负责菜单展开状态、悬停状态、鼠标追踪、右键菜单、拖放目标的处理
  - 加载时调用 `MenuStoreLoad()` 读取 `Menu.ini`；每次界面修改后调用 `MenuStoreSave()` 保存
  - 启动快捷方式时在后台线程调用 `ShellExecuteW`，避免慢程序阻塞界面；快捷方式与一级菜单的自定义图标由后台线程池异步提取并预加载（`.exe/.dll/.ico` 等直接读取图标资源，`.lnk` 经 `IShellLinkW` 解析，其余按扩展名取默认图标，避免调用可能阻塞的 Shell 图标服务）；绘制时只读缓存，未就绪先绘制首字徽标，完成后通过 `IconLoadedMessage` 回填并刷新
  - 菜单 / 快捷方式的数量上限检查与删除确认提示
- **`SettingsWindow.c/.h`** — 设置窗体
  - 模态窗口，包含「界面」「设置」两个选项卡
  - 编辑 `AppConfig` 的副本，点击「确定」时校验并写回 `Config.ini`，同时应用系统集成设置
  - 调用 `SystemIntegrationQueryAutoStart()` 检测开机启动项是否指向旧路径
- **`MenuItemDialog.c/.h`** — 通用模态输入框
  - `showCommand = TRUE`：名称 + 命令类型（程序 / 网址 / 文件路径 / 文件夹）+「浏览...」（添加快捷方式）
  - `showCommand = FALSE`：仅名称；传入 `iconBuffer` 时额外提供菜单图标选择（添加 / 重命名一级菜单）
  - 配色取自 `ThemePalette`，与当前主题保持一致

### 工具层

| 模块 | 职责 |
| --- | --- |
| `AppPath` | 通过 `GetModuleFileNameW` 解析程序目录，拼接 `Config`、`Config\Config.ini`、`Config\Menu.ini`、`Log` 子路径；确保目录存在 |
| `ConfigStore` | `AppConfig` 结构体定义；`Config.ini` 的加载 / 保存 / 默认值 / 范围钳制（`ConfigClamp`）；枚举与文本互转 |
| `MenuStore` | `MenuStore`（一级菜单 + 二级快捷方式）的数据结构与增删改（含 `MenuStoreMoveShortcut` 拖动排序 / 跨分类移动）；`Menu.ini` 的加载 / 保存；输入清理（移除 `\|` 与换行） |
| `SystemIntegration` | 读写 `HKCU\...\CurrentVersion\Run` 下的 `LiuyTools` 值；用 `IShellLinkW` 创建 / 删除桌面 `LiuyTools.lnk` |
| `ThemePalette` | 根据 `Theme` 与 `AccentColor` 生成主窗体、对话框共用的完整调色板；`ThemeMixColor` 按比例混色 |
| `DpiSupport` | 动态加载 `SetProcessDpiAwarenessContext`（Per-Monitor V2，Win10 1703+），失败则回退 `SetProcessDPIAware`；`GetDpiForWindow` 获取窗口 DPI，旧系统回退 `GetDeviceCaps` |
| `Logger` | 按天写入 `Log\YYYY-MM-DD.log`（UTF-8），仅记录 `ERROR`；临界区保护；单日超 5 MB 滚动为 `.log.1`；初始化时清理 30 天前日志 |

## 数据流

### 配置加载

```
main.c
  └─ ConfigLoad(&config, "<exe>\Config\Config.ini")
       ├─ ConfigSetDefaults()        先填默认值
       ├─ 读取文本（UTF-8 BOM / UTF-16LE BOM / ANSI）
       ├─ 逐行解析 key=value（忽略 [节]、; 与 # 注释）
       └─ ConfigClamp()              越界值钳制到合法范围
```

保存时 `ConfigSave()` 先写 `<file>.tmp` 并 `FlushFileBuffers`，再用 `MoveFileExW(..., MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)` 原子替换。

### 菜单加载

```
MainWindowCreate()
  └─ MenuStoreLoad(&menu, "<exe>\Config\Menu.ini")
       ├─ 解析 [Menu] 段的 Count / ItemN（名称 | 图标路径）
       ├─ 解析 [CategoryN] 段的 ItemN（名称 | 命令）
       └─ 按 [Menu] 的顺序组装菜单，跳过空名称的项
```

保存时 `MenuStoreSave()` 按相同格式输出，以 UTF-8 带 BOM 编码，同样采用临时文件 + 原子替换。

### 启动快捷方式

```
用户单击快捷方式
  ├─ 立即显示「正在启动：xxx…」反馈
  └─ 创建后台线程 → ShellExecuteW(NULL, L"open", 命令, NULL, NULL, SW_SHOWNORMAL)
       ├─ 成功 → 提示「已启动：xxx」
       └─ 失败 → 弹窗提示并写入错误日志
```

## 关键设计决策

1. **配置写入必须原子**：先写临时文件、刷盘、再替换，防止断电或崩溃时留下半截的 `Config.ini` / `Menu.ini`。
2. **读取失败不覆盖**：`ConfigLoad` / `MenuStoreLoad` 区分「文件不存在（可写入默认值）」与「文件存在但读取失败（禁止覆盖）」，避免用户手写配置因一时错误被默认值冲掉。
3. **统一调色板**：所有窗口通过 `ThemePaletteBuild()` 获取颜色，新增主题只需修改 `ThemePalette.c`。
4. **全链路宽字符**：内部一律使用 UTF-16（`wchar_t`）与 `*W` 系列 API；文件落盘才转换为 UTF-8，名称支持任意 Unicode 字符。
5. **通过 Shell 启动而非 `CreateProcess`**：`ShellExecuteW` 天然支持程序、`.lnk`、文档、文件夹与网址。
6. **后台线程启动**：慢启动程序（如大型游戏）不会卡住主窗体绘制与消息响应。
7. **按 DPI 缩放所有尺寸**：界面尺寸以 96 DPI 逻辑像素定义，绘制与命中测试时按当前窗口 DPI 统一缩放。
8. **无第三方依赖**：只链接 Windows 系统库，产物为单个 exe，便于分发与审计。

## 数据限制

以下常量定义在 `Util/MenuStore.h`：

| 常量 | 值 | 含义 |
| --- | --- | --- |
| `MaxMenuCategories` | 32 | 一级菜单上限 |
| `MaxMenuShortcuts` | 32 | 每个一级菜单的快捷方式上限 |
| `MenuNameCapacity` | 64 | 名称缓冲区（含结尾 NUL） |
| `MenuPathCapacity` | 520 | 命令 / 图标路径缓冲区（支持长路径） |
| `MenuCommandCapacity` | 260 | 保留用于兼容旧引用 |

## 构建产物

- `build/bin/LiuyTools.exe`：主程序（WIN32 GUI 子系统，静态链接 C 运行时）
- `build/bin/Config/Config.ini`、`Menu.ini`：构建后自动从 `src/Config/` 复制，供首次运行使用

`src/CMakeLists.txt` 末尾保留了一段被注释掉的单元测试配置（目标名 `AuditTests`，依赖 `Tests/AuditTests.c`）。当前仓库尚未包含 `Tests/` 目录，启用前需先补充测试源码。
