#ifndef SHORTCUT_RESOLVER_H
#define SHORTCUT_RESOLVER_H

#include <windows.h>

// 若 path 是快捷方式（.lnk / .url），解析为实际目标后再输出：
//   .lnk -> 目标路径（若快捷方式带启动参数则拼接为 "目标路径" 参数）
//   .url -> 其中的 URL
// 不是快捷方式或解析失败时原样输出，保证条目仍可使用。
void ResolveShortcutPath(const wchar_t* path, wchar_t* output, int capacity);

// 把命令拆分为程序/文件路径与参数，供 ShellExecuteW 分别传入 lpFile / lpParameters。
// ShellExecuteW 的 lpFile 不接受 "路径 参数" 形式的整串命令，带参数的快捷方式需先拆分：
//   "C:\Program Files\App\app.exe" -arg  ->  file=C:\Program Files\App\app.exe, parameters=-arg
//   C:\App\app.exe -arg                   ->  file=C:\App\app.exe, parameters=-arg
//   C:\Program Files\App\app.exe -arg     ->  file=C:\Program Files\App\app.exe, parameters=-arg（按已存在的路径前缀推断）
void SplitCommandForLaunch(const wchar_t* command, wchar_t* file, int fileCapacity,
    wchar_t* parameters, int parameterCapacity);

#endif // SHORTCUT_RESOLVER_H
