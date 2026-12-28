#include "TextRenderer.h"
#include <d2d1.h>
#include <dwrite.h>
#include <cwchar>
#include <cstring>
#include <cmath>

// 手动声明接口 GUID，避免不同 MinGW 发行版中 uuid 库符号的差异
static const GUID kIidDWriteFactory = { 0xb859ee5a, 0xd838, 0x4b5b, { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 } };
static const GUID kIidD2D1Factory = { 0x06152247, 0x6f50, 0x465a, { 0x92, 0x45, 0x11, 0x8b, 0xfd, 0x3b, 0x60, 0x07 } };

typedef struct UiFaceSpec {
    BOOL display;             // 标题类字体优先使用 Display 变体
    float size;               // 逻辑像素字号（96 DPI 下的像素高度）
    DWRITE_FONT_WEIGHT weight;
} UiFaceSpec;

static const UiFaceSpec kFaceSpecs[UiTextFaceCount] = {
    { TRUE, 18.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD },   // Title
    { FALSE, 15.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD },  // Category
    { FALSE, 14.0f, DWRITE_FONT_WEIGHT_NORMAL },     // Body
    { FALSE, 13.0f, DWRITE_FONT_WEIGHT_NORMAL }      // Command
};

static IDWriteFactory* g_dwriteFactory = NULL;
static ID2D1Factory* g_d2dFactory = NULL;
static ID2D1DCRenderTarget* g_renderTarget = NULL;
static IDWriteTextFormat* g_formats[UiTextFaceCount][3] = {};
static IDWriteInlineObject* g_ellipsis[UiTextFaceCount][3] = {};
static int g_dpi = 0;

// 帧内文字命令队列：避免每条文字都单独 BeginDraw/EndDraw（每次约 1.5ms 固定开销）
enum {
    UiTextMaxCommands = 512,
    UiTextMaxChars = 160
};

typedef struct UiTextCommand {
    RECT rect;
    RECT clip;
    COLORREF color;
    int face;
    int align;
    int length;
    wchar_t text[UiTextMaxChars];
} UiTextCommand;

static UiTextCommand g_commands[UiTextMaxCommands];
static int g_commandCount = 0;
static BOOL g_frameActive = FALSE;
static HDC g_frameDc = NULL;
static RECT g_frameBounds = { 0, 0, 0, 0 };

static BOOL HasFontFamily(const wchar_t* familyName)
{
    IDWriteFontCollection* collection = NULL;
    if (FAILED(g_dwriteFactory->GetSystemFontCollection(&collection, FALSE)) || collection == NULL) {
        return FALSE;
    }
    UINT32 index = 0;
    BOOL exists = FALSE;
    collection->FindFamilyName(familyName, &index, &exists);
    collection->Release();
    return exists;
}

static const wchar_t* PickFontFamily(BOOL display)
{
    static const wchar_t* displayCandidates[] = {
        L"Segoe UI Variable Display", L"Segoe UI Variable Text", L"Segoe UI", L"Microsoft YaHei UI", L"Microsoft YaHei"
    };
    static const wchar_t* textCandidates[] = {
        L"Segoe UI Variable Text", L"Segoe UI", L"Microsoft YaHei UI", L"Microsoft YaHei"
    };
    const wchar_t* const* candidates = display ? displayCandidates : textCandidates;
    int count = display ? (int)(sizeof(displayCandidates) / sizeof(displayCandidates[0]))
        : (int)(sizeof(textCandidates) / sizeof(textCandidates[0]));
    for (int index = 0; index < count; index++) {
        if (HasFontFamily(candidates[index])) {
            return candidates[index];
        }
    }
    return NULL; // 交给 DirectWrite 使用系统默认字体
}

static void ReleaseFormats(void)
{
    for (int face = 0; face < UiTextFaceCount; face++) {
        for (int align = 0; align < 3; align++) {
            if (g_formats[face][align] != NULL) {
                g_formats[face][align]->Release();
                g_formats[face][align] = NULL;
            }
            if (g_ellipsis[face][align] != NULL) {
                g_ellipsis[face][align]->Release();
                g_ellipsis[face][align] = NULL;
            }
        }
    }
}

static const wchar_t* g_displayFamily = NULL;
static const wchar_t* g_textFamily = NULL;

static BOOL CreateFormatsForDpi(int dpi)
{
    ReleaseFormats();
    if (g_dwriteFactory == NULL) {
        return FALSE;
    }
    if (g_displayFamily == NULL) {
        g_displayFamily = PickFontFamily(TRUE);
        g_textFamily = PickFontFamily(FALSE);
    }

    DWRITE_TEXT_ALIGNMENT dwriteAligns[3] = {
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_TEXT_ALIGNMENT_CENTER,
        DWRITE_TEXT_ALIGNMENT_TRAILING
    };
    DWRITE_TRIMMING trimming = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };

    for (int face = 0; face < UiTextFaceCount; face++) {
        float pixelSize = kFaceSpecs[face].size * (float)dpi / 96.0f;
        const wchar_t* family = kFaceSpecs[face].display ? g_displayFamily : g_textFamily;
        for (int align = 0; align < 3; align++) {
            IDWriteTextFormat* format = NULL;
            HRESULT hr = g_dwriteFactory->CreateTextFormat(family, NULL, kFaceSpecs[face].weight,
                DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, pixelSize, L"zh-CN", &format);
            if (FAILED(hr) || format == NULL) {
                continue;
            }
            format->SetTextAlignment(dwriteAligns[align]);
            format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            IDWriteInlineObject* ellipsis = NULL;
            if (SUCCEEDED(g_dwriteFactory->CreateEllipsisTrimmingSign(format, &ellipsis))) {
                format->SetTrimming(&trimming, ellipsis);
                g_ellipsis[face][align] = ellipsis;
            }
            g_formats[face][align] = format;
        }
    }
    return g_formats[UiTextFaceBody][0] != NULL;
}

extern "C" BOOL UiTextInit(void)
{
    if (g_renderTarget != NULL) {
        return TRUE;
    }
    if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, kIidDWriteFactory, (IUnknown**)&g_dwriteFactory)) ||
        g_dwriteFactory == NULL) {
        return FALSE;
    }
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, kIidD2D1Factory, NULL, (void**)&g_d2dFactory)) ||
        g_d2dFactory == NULL) {
        return FALSE;
    }

    D2D1_PIXEL_FORMAT pixelFormat;
    pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
    pixelFormat.alphaMode = D2D1_ALPHA_MODE_IGNORE;
    D2D1_RENDER_TARGET_PROPERTIES properties;
    properties.type = D2D1_RENDER_TARGET_TYPE_DEFAULT;
    properties.pixelFormat = pixelFormat;
    properties.dpiX = 0.0f;
    properties.dpiY = 0.0f;
    properties.usage = D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE;
    properties.minLevel = D2D1_FEATURE_LEVEL_DEFAULT;
    if (FAILED(g_d2dFactory->CreateDCRenderTarget(&properties, &g_renderTarget)) || g_renderTarget == NULL) {
        return FALSE;
    }
    g_renderTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    if (g_dpi > 0) {
        return CreateFormatsForDpi(g_dpi);
    }
    return TRUE;
}

extern "C" void UiTextShutdown(void)
{
    ReleaseFormats();
    if (g_renderTarget != NULL) {
        g_renderTarget->Release();
        g_renderTarget = NULL;
    }
    if (g_d2dFactory != NULL) {
        g_d2dFactory->Release();
        g_d2dFactory = NULL;
    }
    if (g_dwriteFactory != NULL) {
        g_dwriteFactory->Release();
        g_dwriteFactory = NULL;
    }
    g_dpi = 0;
}

extern "C" void UiTextSetDpi(int dpi)
{
    if (dpi <= 0) {
        dpi = 96;
    }
    if (g_dpi == dpi && g_formats[UiTextFaceBody][0] != NULL) {
        return;
    }
    g_dpi = dpi;
    if (g_dwriteFactory != NULL) {
        CreateFormatsForDpi(dpi);
    }
}

static D2D1_COLOR_F ToD2DColor(COLORREF color)
{
    D2D1_COLOR_F result;
    result.r = (FLOAT)GetRValue(color) / 255.0f;
    result.g = (FLOAT)GetGValue(color) / 255.0f;
    result.b = (FLOAT)GetBValue(color) / 255.0f;
    result.a = 1.0f;
    return result;
}

extern "C" void UiTextBeginFrame(HDC dc, const RECT* bounds)
{
    g_commandCount = 0;
    g_frameDc = dc;
    if (bounds != NULL) {
        g_frameBounds = *bounds;
    } else {
        g_frameBounds.left = 0;
        g_frameBounds.top = 0;
        g_frameBounds.right = 100000;
        g_frameBounds.bottom = 100000;
    }
    g_frameActive = TRUE;
}

extern "C" void UiTextFlush(void)
{
    if (!g_frameActive) {
        return;
    }
    int count = g_commandCount;
    g_commandCount = 0;
    if (count == 0 || g_renderTarget == NULL || g_frameDc == NULL) {
        return;
    }
    RECT bindRect = g_frameBounds;
    if (FAILED(g_renderTarget->BindDC(g_frameDc, &bindRect))) {
        return;
    }
    g_renderTarget->BeginDraw();
    g_renderTarget->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_CLEARTYPE);

    D2D1_COLOR_F initialColor = { 0.0f, 0.0f, 0.0f, 1.0f };
    ID2D1SolidColorBrush* brush = NULL;
    g_renderTarget->CreateSolidColorBrush(initialColor, &brush);

    for (int index = 0; index < count; index++) {
        const UiTextCommand* command = &g_commands[index];
        if (brush == NULL) {
            break;
        }
        IDWriteTextFormat* format = g_formats[command->face][command->align];
        if (format == NULL) {
            continue;
        }
        int width = (int)(command->rect.right - command->rect.left);
        int height = (int)(command->rect.bottom - command->rect.top);
        if (width <= 0 || height <= 0) {
            continue;
        }
        IDWriteTextLayout* layout = NULL;
        HRESULT hr = g_dwriteFactory->CreateTextLayout(command->text, (UINT32)command->length, format,
            (FLOAT)width, (FLOAT)height, &layout);
        if (FAILED(hr) || layout == NULL) {
            continue;
        }
        brush->SetColor(ToD2DColor(command->color));

        BOOL needClip = command->clip.left > command->rect.left || command->clip.top > command->rect.top ||
            command->clip.right < command->rect.right || command->clip.bottom < command->rect.bottom;
        if (needClip) {
            D2D1_RECT_F clipRect;
            clipRect.left = (FLOAT)command->clip.left;
            clipRect.top = (FLOAT)command->clip.top;
            clipRect.right = (FLOAT)command->clip.right;
            clipRect.bottom = (FLOAT)command->clip.bottom;
            if (clipRect.right <= clipRect.left || clipRect.bottom <= clipRect.top) {
                layout->Release();
                continue;
            }
            g_renderTarget->PushAxisAlignedClip(&clipRect, D2D1_ANTIALIAS_MODE_ALIASED);
        }
        D2D1_POINT_2F origin;
        origin.x = (FLOAT)command->rect.left;
        origin.y = (FLOAT)command->rect.top;
        g_renderTarget->DrawTextLayout(origin, layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
        if (needClip) {
            g_renderTarget->PopAxisAlignedClip();
        }
        layout->Release();
    }

    if (brush != NULL) {
        brush->Release();
    }
    g_renderTarget->EndDraw();
}

extern "C" void UiTextEndFrame(void)
{
    if (!g_frameActive) {
        return;
    }
    UiTextFlush();
    g_frameActive = FALSE;
    g_frameDc = NULL;
}

extern "C" BOOL UiTextDraw(HDC dc, const RECT* rect, const wchar_t* text, int face, COLORREF color, int align)
{
    if (g_renderTarget == NULL || dc == NULL || rect == NULL || text == NULL || text[0] == L'\0') {
        return FALSE;
    }
    if (face < 0 || face >= UiTextFaceCount) {
        face = UiTextFaceBody;
    }
    if (align < 0 || align > 2) {
        align = UiTextAlignLeft;
    }
    if (g_formats[face][align] == NULL) {
        return FALSE;
    }

    if (g_frameActive) {
        // 入队，稍后统一在一次 BeginDraw/EndDraw 中绘制
        if (g_commandCount >= UiTextMaxCommands) {
            return TRUE; // 超出上限时静默丢弃，避免回退到低速的逐条 GDI 绘制
        }
        UiTextCommand* command = &g_commands[g_commandCount];
        command->rect = *rect;
        RECT clip;
        if (GetClipBox(dc, &clip) > 0) {
            command->clip = clip;
        } else {
            command->clip = g_frameBounds;
        }
        command->color = color;
        command->face = face;
        command->align = align;
        size_t length = wcslen(text);
        if (length > UiTextMaxChars - 1) {
            length = UiTextMaxChars - 1;
        }
        memcpy(command->text, text, length * sizeof(wchar_t));
        command->text[length] = L'\0';
        command->length = (int)length;
        g_commandCount++;
        return TRUE;
    }

    IDWriteTextFormat* format = g_formats[face][align];
    int width = (int)(rect->right - rect->left);
    int height = (int)(rect->bottom - rect->top);
    if (width <= 0 || height <= 0) {
        return TRUE;
    }

    // DCRenderTarget 坐标原点为绑定矩形左上角，之后在局部坐标 (0,0) 处绘制
    RECT bindRect = *rect;
    if (FAILED(g_renderTarget->BindDC(dc, &bindRect))) {
        return FALSE;
    }
    g_renderTarget->BeginDraw();

    IDWriteTextLayout* layout = NULL;
    HRESULT hr = g_dwriteFactory->CreateTextLayout(text, (UINT32)wcslen(text), format,
        (FLOAT)width, (FLOAT)height, &layout);
    BOOL drawn = FALSE;
    if (SUCCEEDED(hr) && layout != NULL) {
        D2D1_COLOR_F d2dColor = ToD2DColor(color);
        ID2D1SolidColorBrush* brush = NULL;
        if (SUCCEEDED(g_renderTarget->CreateSolidColorBrush(d2dColor, &brush)) && brush != NULL) {
            D2D1_POINT_2F origin = { 0.0f, 0.0f };
            g_renderTarget->DrawTextLayout(origin, layout, brush, D2D1_DRAW_TEXT_OPTIONS_CLIP);
            brush->Release();
            drawn = TRUE;
        }
        layout->Release();
    }
    hr = g_renderTarget->EndDraw();
    if (FAILED(hr)) {
        return FALSE;
    }
    return drawn;
}

extern "C" int UiTextMeasureWidth(const wchar_t* text, int face)
{
    if (g_dwriteFactory == NULL || text == NULL || text[0] == L'\0') {
        return 0;
    }
    if (face < 0 || face >= UiTextFaceCount) {
        face = UiTextFaceBody;
    }
    IDWriteTextFormat* format = g_formats[face][UiTextAlignLeft];
    if (format == NULL) {
        return 0;
    }
    IDWriteTextLayout* layout = NULL;
    if (FAILED(g_dwriteFactory->CreateTextLayout(text, (UINT32)wcslen(text), format, 10000.0f, 1000.0f, &layout)) ||
        layout == NULL) {
        return 0;
    }
    DWRITE_TEXT_METRICS metrics;
    ZeroMemory(&metrics, sizeof(metrics));
    layout->GetMetrics(&metrics);
    layout->Release();
    return (int)ceilf(metrics.widthIncludingTrailingWhitespace);
}
