# 参与贡献

感谢你愿意为 LiuyTools 提交 Issue 或 Pull Request。本文说明开发环境、代码约定与自测清单。

## 开发环境

| 工具 | 要求 |
| --- | --- |
| CMake | 3.20 及以上 |
| 编译器 | MinGW-w64 GCC（支持 C23）+ G++（支持 C++17），推荐 MSYS2 UCRT64 |
| 生成器 | MinGW Makefiles |

```bash
cmake -S src -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release
cmake --build build
./build/bin/LiuyTools.exe
```

## 代码约定

- **语言**：主体使用 C（C23，`CMAKE_C_EXTENSIONS OFF`）；仅 `src/UI/TextRenderer.cpp` 使用 C++ 封装 DirectWrite/Direct2D 文字渲染，并通过 C 接口（`TextRenderer.h`）暴露给 C 代码。
- **字符串与文件**：内部统一使用 UTF-16（`wchar_t`）与 `*W` 系列 API，文件落盘才转换为 UTF-8；配置与菜单写入使用「临时文件 + `MoveFileExW` 原子替换」，读取失败时不得覆盖原文件。
- **依赖**：不引入第三方库，只链接 Windows 系统库（`user32`、`gdi32`、`shell32`、`comdlg32`、`advapi32`、`ole32`、`uuid`、`dwrite`、`d2d1`）。
- **DPI 缩放**：新增界面尺寸一律以 96 DPI 逻辑像素定义，绘制与命中测试时通过 `ScaleValue()` 按当前 DPI 缩放。
- **颜色**：颜色统一从 `ThemePalette` 读取，新增配色需覆盖经典 / Windows 7 / Windows 11 三套主题并在 `ThemePalette.c` 中维护。
- **界面文字**：主窗体文字通过 `DrawMenuText()` 绘制（DirectWrite 优先，失败时回退 GDI），并配合每帧 `UiTextBeginFrame` / `UiTextFlush` / `UiTextEndFrame` 批量提交；不要直接在主窗体新增分散的 `DrawTextW` 调用。
- **警告**：项目开启 `-Wall -Wextra`，提交前应保证编译零警告。
- **注释与日志**：注释使用中文，解释「为什么」而非重复代码；用户可见日志只记录 `LoggerError`（`LoggerInfo` / `LoggerWarn` 为保留接口）。

## 提交前自测清单

- [ ] 三套主题下界面显示与文字清晰度正常，高 DPI（如 125% / 150%）下布局无错位
- [ ] 添加 / 重命名 / 删除一级菜单与快捷方式，重启后配置保留
- [ ] 拖动快捷方式调整顺序、跨分类移动、拖到列表边缘自动滚动；拖动一级菜单排序
- [ ] 带参数的程序命令（如 `"C:\App\app.exe" --arg`）可以正常启动，失败时有提示并写入错误日志
- [ ] 配置文件为 UTF-8、UTF-16LE、ANSI 时均可正确读取；损坏文件不会被默认值覆盖
- [ ] 断网或图标失效时界面不卡死，图标回退为首字徽标
