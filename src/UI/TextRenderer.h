#ifndef TEXT_RENDERER_H
#define TEXT_RENDERER_H

#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// 基于 DirectWrite + Direct2D 的界面文字绘制：
//   - 采用 Segoe UI Variable / Segoe UI + 中文自动回退（微软雅黑 UI），字重层次更自然
//   - DirectWrite ClearType 抗锯齿与字形微调，解决 GDI DrawText 小字号中文发虚、笔画粗细不均的问题
//   - 初始化失败（旧系统缺少 Direct2D）时返回 FALSE，调用方回退到 GDI 绘制
// 注意：所有函数只能在界面线程调用。

enum {
    UiTextFaceTitle = 0,     // 标题（半粗显示体）
    UiTextFaceCategory = 1,  // 一级菜单名称（半粗）
    UiTextFaceBody = 2,      // 正文 / 按钮（常规）
    UiTextFaceCommand = 3,   // 辅助文字：快捷方式名称、提示（常规小字）
    UiTextFaceCount = 4
};

enum {
    UiTextAlignLeft = 0,
    UiTextAlignCenter = 1,
    UiTextAlignRight = 2
};

BOOL UiTextInit(void);
void UiTextShutdown(void);
// 设置当前 DPI（96 = 100%），字号会随 DPI 缩放；绘制坐标仍使用像素
void UiTextSetDpi(int dpi);

// 一帧内批量绘制：BeginFrame 后所有 UiTextDraw 仅入队，Flush/EndFrame 时合并为
// 一次 Direct2D BeginDraw/EndDraw 提交（每批固定开销约 1.5ms，逐条提交会非常慢）。
// 绘制过程中若有不透明 GDI 图层会盖住已排队的文字，需先调用 UiTextFlush。
void UiTextBeginFrame(HDC dc, const RECT* bounds);
void UiTextFlush(void);
void UiTextEndFrame(void);

// 在 rect 内单行绘制文字，垂直居中，超出宽度自动加省略号；成功返回 TRUE。
// 处于 BeginFrame/EndFrame 之间时只入队；否则立即单独绘制。
BOOL UiTextDraw(HDC dc, const RECT* rect, const wchar_t* text, int face, COLORREF color, int align);
// 测量单行文字像素宽度（用于浮层自适应宽度）；失败返回 0
int UiTextMeasureWidth(const wchar_t* text, int face);

#ifdef __cplusplus
}
#endif

#endif // TEXT_RENDERER_H
