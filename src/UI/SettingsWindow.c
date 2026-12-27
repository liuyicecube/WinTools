#include "SettingsWindow.h"
#include "DpiSupport.h"
#include "Logger.h"
#include "SystemIntegration.h"
#include "ThemePalette.h"
#include <strsafe.h>
#include <commdlg.h>
#include <stdlib.h>
#include <wchar.h>

enum {
    SettingsBaseDpi = 96,
    SettingsClientWidth = 460,
    SettingsClientHeight = 470,
    SettingsTabHeight = 46,
    SettingsTabWidth = 100,
    SettingsButtonWidth = 88,
    SettingsButtonHeight = 32,
    MaxPageControls = 24
};

enum {
    IdThemeClassic = 401,
    IdThemeWin7 = 402,
    IdThemeWin11 = 403,
    IdAccentLabel = 411,
    IdPickColor = 412,
    IdResetColor = 413,
    IdEdgeCombo = 420,
    IdPanelSizeEdit = 421,
    IdAutoHideCheck = 422,
    IdHideDelayEdit = 423,
    IdAnimationEdit = 424,
    IdAutoStartCheck = 425,
    IdDesktopShortcutCheck = 426,
    IdResetDefaults = 430,
    IdStaticBase = 500
};

static const wchar_t SettingsClassName[] = L"LiuyToolsSettingsWindow";

typedef struct SettingsPalette {
    COLORREF Background;
    COLORREF TabActive;
    COLORREF Divider;
    COLORREF Text;
    COLORREF Muted;
} SettingsPalette;

static SettingsPalette SettingsColors;
static HBRUSH SettingsBackgroundBrush;
static HBRUSH SettingsPanelBrush;

static BOOL SettingsClassRegistered;
static HINSTANCE SettingsInstance;
static HWND SettingsWindowHandle;
static HWND Page0Controls[MaxPageControls];
static int Page0ControlCount;
static HWND Page1Controls[MaxPageControls];
static int Page1ControlCount;
static HWND AccentLabelControl;
static HWND EdgeComboControl;
static HWND PanelSizeEditControl;
static HWND AutoHideCheckControl;
static HWND HideDelayEditControl;
static HWND AnimationEditControl;
static HWND AutoStartCheckControl;
static HWND DesktopShortcutCheckControl;
static HFONT SettingsFont;
static HFONT SettingsTabFont;
static UINT SettingsDpi;
static int SettingsTab;        // 0 = 界面，1 = 设置
static BOOL SettingsAccepted;
static BOOL SettingsInitializing;   // 初始化控件期间忽略单选框的程序化通知
static AppConfig SettingsConfig;
static AppConfig* SettingsResultConfig;

static int SettingsScale(int logical)
{
    return MulDiv(logical, (int)SettingsDpi, SettingsBaseDpi);
}

static COLORREF SettingsPanelColor = RGB(255, 255, 255);

// 按当前选择的界面风格计算设置窗体的配色（与主窗体共用同一套调色板构建逻辑）
static void UpdateSettingsPalette(void)
{
    ThemePalette palette;
    ThemePaletteBuild(&SettingsConfig, &palette);
    SettingsColors.Background = palette.DialogBackground;
    SettingsColors.TabActive = palette.DialogPanel;
    SettingsColors.Divider = palette.DialogDivider;
    SettingsColors.Text = palette.DialogText;
    SettingsColors.Muted = palette.DialogMuted;
    SettingsPanelColor = palette.DialogPanel;

    if (SettingsBackgroundBrush != NULL) {
        DeleteObject(SettingsBackgroundBrush);
        SettingsBackgroundBrush = NULL;
    }
    if (SettingsPanelBrush != NULL) {
        DeleteObject(SettingsPanelBrush);
        SettingsPanelBrush = NULL;
    }
    SettingsBackgroundBrush = CreateSolidBrush(SettingsColors.Background);
    SettingsPanelBrush = CreateSolidBrush(SettingsPanelColor);
}

static COLORREF GetConfiguredAccent(const AppConfig* config)
{
    if (config->AccentColor != 0) {
        return (COLORREF)(config->AccentColor & 0xFFFFFF);
    }
    return ThemeDefaultAccent(config->Theme);
}

static void RegisterPageControl(int page, HWND control)
{
    if (control == NULL) {
        return;
    }
    if (page == 0) {
        if (Page0ControlCount < MaxPageControls) {
            Page0Controls[Page0ControlCount++] = control;
        }
    } else if (Page1ControlCount < MaxPageControls) {
        Page1Controls[Page1ControlCount++] = control;
    }
}

static HWND CreateSettingsControl(HWND parent, const wchar_t* className, const wchar_t* text,
    DWORD style, DWORD exStyle, int x, int y, int width, int height, int id)
{
    return CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | style,
        SettingsScale(x), SettingsScale(y), SettingsScale(width), SettingsScale(height),
        parent, (HMENU)(INT_PTR)id, SettingsInstance, NULL);
}

static HWND CreatePageControl(HWND parent, int page, const wchar_t* className, const wchar_t* text,
    DWORD style, DWORD exStyle, int x, int y, int width, int height, int id)
{
    HWND control = CreateSettingsControl(parent, className, text, style, exStyle, x, y, width, height, id);
    if (control != NULL) {
        SendMessageW(control, WM_SETFONT, (WPARAM)SettingsFont, TRUE);
        RegisterPageControl(page, control);
    }
    return control;
}

static void UpdateAccentLabel(HWND window)
{
    (void)window;
    if (AccentLabelControl == NULL) {
        return;
    }
    wchar_t text[64];
    if (SettingsConfig.AccentColor == 0) {
        StringCchCopyW(text, ARRAYSIZE(text), L"默认（跟随主题）");
    } else {
        COLORREF color = (COLORREF)(SettingsConfig.AccentColor & 0xFFFFFF);
        StringCchPrintfW(text, ARRAYSIZE(text), L"#%02X%02X%02X",
            GetRValue(color), GetGValue(color), GetBValue(color));
    }
    SetWindowTextW(AccentLabelControl, text);
}

static void SetNumericText(HWND edit, int value)
{
    if (edit == NULL) {
        return;
    }
    wchar_t text[32];
    StringCchPrintfW(text, ARRAYSIZE(text), L"%d", value);
    SetWindowTextW(edit, text);
}

static void CreateSettingsControls(HWND window)
{
    UpdateSettingsPalette();
    SettingsFont = CreateFontW(-SettingsScale(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    SettingsTabFont = CreateFontW(-SettingsScale(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");

    int staticId = IdStaticBase;
    HWND control;

    // ---------------- 第 0 页：界面 ----------------
    CreatePageControl(window, 0, L"STATIC", L"界面风格", 0, 0, 24, 60, 400, 24, staticId++);
    CreatePageControl(window, 0, L"BUTTON", L"老式 Windows 灰白界面（经典）",
        WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 0, 40, 90, 390, 24, IdThemeClassic);
    CreatePageControl(window, 0, L"BUTTON", L"Windows 7 界面（Aero 蓝）",
        BS_AUTORADIOBUTTON, 0, 40, 120, 390, 24, IdThemeWin7);
    CreatePageControl(window, 0, L"BUTTON", L"Windows 11 界面（现代浅色）",
        BS_AUTORADIOBUTTON, 0, 40, 150, 390, 24, IdThemeWin11);

    CreatePageControl(window, 0, L"STATIC", L"主题颜色", 0, 0, 24, 196, 400, 24, staticId++);
    AccentLabelControl = CreatePageControl(window, 0, L"STATIC", L"",
        0, 0, 118, 228, 300, 24, IdAccentLabel);
    CreatePageControl(window, 0, L"BUTTON", L"选择颜色...",
        WS_TABSTOP | BS_PUSHBUTTON, 0, 40, 270, 110, 30, IdPickColor);
    CreatePageControl(window, 0, L"BUTTON", L"恢复默认颜色",
        WS_TABSTOP | BS_PUSHBUTTON, 0, 160, 270, 110, 30, IdResetColor);
    CreatePageControl(window, 0, L"STATIC", L"提示：颜色会应用到标题栏、按钮、图标与高亮。",
        0, 0, 40, 314, 400, 24, staticId++);

    // ---------------- 第 1 页：设置 ----------------
    CreatePageControl(window, 1, L"STATIC", L"停靠边缘", 0, 0, 24, 62, 180, 24, staticId++);
    EdgeComboControl = CreatePageControl(window, 1, L"COMBOBOX", L"",
        WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 0, 220, 58, 200, 130, IdEdgeCombo);
    if (EdgeComboControl != NULL) {
        SendMessageW(EdgeComboControl, CB_ADDSTRING, 0, (LPARAM)L"左侧边缘");
        SendMessageW(EdgeComboControl, CB_ADDSTRING, 0, (LPARAM)L"右侧边缘");
        SendMessageW(EdgeComboControl, CB_ADDSTRING, 0, (LPARAM)L"顶部边缘");
        SendMessageW(EdgeComboControl, CB_ADDSTRING, 0, (LPARAM)L"底部边缘");
        SendMessageW(EdgeComboControl, CB_SETCURSEL, (WPARAM)SettingsConfig.Edge, 0);
    }

    CreatePageControl(window, 1, L"STATIC", L"面板厚度（像素）", 0, 0, 24, 104, 190, 24, staticId++);
    PanelSizeEditControl = CreatePageControl(window, 1, L"EDIT", L"",
        WS_TABSTOP | ES_LEFT | ES_AUTOHSCROLL | ES_NUMBER, WS_EX_CLIENTEDGE, 220, 100, 90, 26, IdPanelSizeEdit);
    CreatePageControl(window, 1, L"STATIC", L"范围：160 ~ 1200", 0, 0, 320, 104, 130, 24, staticId++);

    AutoHideCheckControl = CreatePageControl(window, 1, L"BUTTON", L"鼠标离开后自动收起（取消勾选则固定显示）",
        WS_TABSTOP | BS_AUTOCHECKBOX, 0, 40, 142, 400, 24, IdAutoHideCheck);

    CreatePageControl(window, 1, L"STATIC", L"隐藏延迟（毫秒）", 0, 0, 24, 190, 190, 24, staticId++);
    HideDelayEditControl = CreatePageControl(window, 1, L"EDIT", L"",
        WS_TABSTOP | ES_LEFT | ES_AUTOHSCROLL | ES_NUMBER, WS_EX_CLIENTEDGE, 220, 186, 90, 26, IdHideDelayEdit);
    CreatePageControl(window, 1, L"STATIC", L"范围：0 ~ 5000", 0, 0, 320, 190, 130, 24, staticId++);

    CreatePageControl(window, 1, L"STATIC", L"滑出 / 滑入动画时长（毫秒）", 0, 0, 24, 232, 190, 24, staticId++);
    AnimationEditControl = CreatePageControl(window, 1, L"EDIT", L"",
        WS_TABSTOP | ES_LEFT | ES_AUTOHSCROLL | ES_NUMBER, WS_EX_CLIENTEDGE, 220, 228, 90, 26, IdAnimationEdit);
    CreatePageControl(window, 1, L"STATIC", L"0 表示无动画", 0, 0, 320, 232, 130, 24, staticId++);

    AutoStartCheckControl = CreatePageControl(window, 1, L"BUTTON", L"随系统启动（登录 Windows 后自动运行）",
        WS_TABSTOP | BS_AUTOCHECKBOX, 0, 40, 274, 410, 24, IdAutoStartCheck);
    DesktopShortcutCheckControl = CreatePageControl(window, 1, L"BUTTON", L"创建桌面快捷方式",
        WS_TABSTOP | BS_AUTOCHECKBOX, 0, 40, 308, 410, 24, IdDesktopShortcutCheck);

    CreatePageControl(window, 1, L"STATIC", L"提示：所有设置保存在程序目录 Config\\Config.ini。",
        0, 0, 24, 346, 410, 24, staticId++);

    // ---------------- 底部按钮 ----------------
    control = CreateSettingsControl(window, L"BUTTON", L"恢复默认设置", WS_TABSTOP | BS_PUSHBUTTON, 0,
        18, 422, 120, SettingsButtonHeight, IdResetDefaults);
    if (control != NULL) {
        SendMessageW(control, WM_SETFONT, (WPARAM)SettingsFont, TRUE);
    }
    control = CreateSettingsControl(window, L"BUTTON", L"确定", WS_TABSTOP | BS_DEFPUSHBUTTON, 0,
        SettingsClientWidth - 18 - SettingsButtonWidth * 2 - 8, 422, SettingsButtonWidth, SettingsButtonHeight, IDOK);
    if (control != NULL) {
        SendMessageW(control, WM_SETFONT, (WPARAM)SettingsFont, TRUE);
    }
    control = CreateSettingsControl(window, L"BUTTON", L"取消", WS_TABSTOP | BS_PUSHBUTTON, 0,
        SettingsClientWidth - 18 - SettingsButtonWidth, 422, SettingsButtonWidth, SettingsButtonHeight, IDCANCEL);
    if (control != NULL) {
        SendMessageW(control, WM_SETFONT, (WPARAM)SettingsFont, TRUE);
    }

    // 初始化数值
    SettingsInitializing = TRUE;
    CheckRadioButton(window, IdThemeClassic, IdThemeWin11, IdThemeClassic + SettingsConfig.Theme);
    SettingsInitializing = FALSE;
    UpdateAccentLabel(window);
    SetNumericText(PanelSizeEditControl, SettingsConfig.PanelSize);
    SetNumericText(HideDelayEditControl, SettingsConfig.HideDelayMs);
    SetNumericText(AnimationEditControl, SettingsConfig.AnimationMs);
    if (AutoHideCheckControl != NULL) {
        SendMessageW(AutoHideCheckControl, BM_SETCHECK, SettingsConfig.AutoHide ? BST_CHECKED : BST_UNCHECKED, 0);
    }

    // 系统集成状态：读取当前实际状态（注册表启动项 / 桌面快捷方式）
    wchar_t exePath[MAX_PATH];
    DWORD exeLength = GetModuleFileNameW(NULL, exePath, (DWORD)ARRAYSIZE(exePath));
    if (exeLength > 0 && exeLength < ARRAYSIZE(exePath)) {
        if (AutoStartCheckControl != NULL) {
            AutoStartState autoStartState = SystemIntegrationQueryAutoStart(exePath);
            SendMessageW(AutoStartCheckControl, BM_SETCHECK,
                autoStartState == AutoStartMatches ? BST_CHECKED : BST_UNCHECKED, 0);
            if (autoStartState == AutoStartOtherPath) {
                LoggerWarn(L"检测到指向旧版本或其它路径的开机启动项：勾选“随系统启动”并点击确定后将更新为当前程序路径");
            }
            if (autoStartState == AutoStartMatches) {
                LoggerInfo(L"检测到开机启动项已指向当前程序路径");
            }
        }
        if (DesktopShortcutCheckControl != NULL) {
            SendMessageW(DesktopShortcutCheckControl, BM_SETCHECK,
                SystemIntegrationIsDesktopShortcutEnabled(exePath) ? BST_CHECKED : BST_UNCHECKED, 0);
        }
    }
}

static void SwitchSettingsTab(HWND window, int tab)
{
    SettingsTab = tab;
    for (int index = 0; index < Page0ControlCount; index++) {
        ShowWindow(Page0Controls[index], tab == 0 ? SW_SHOW : SW_HIDE);
    }
    for (int index = 0; index < Page1ControlCount; index++) {
        ShowWindow(Page1Controls[index], tab == 1 ? SW_SHOW : SW_HIDE);
    }
    InvalidateRect(window, NULL, TRUE);
}

// 切换选项卡后把键盘焦点移到当前页第一个可操作控件
static void FocusActiveTabControl(HWND window)
{
    if (SettingsTab == 0) {
        HWND radio = GetDlgItem(window, IdThemeClassic + SettingsConfig.Theme);
        if (radio != NULL) {
            SettingsInitializing = TRUE;
            SetFocus(radio);
            SettingsInitializing = FALSE;
        }
    } else if (EdgeComboControl != NULL) {
        SetFocus(EdgeComboControl);
    }
}

static RECT GetAccentSwatchRect(void)
{
    RECT rect;
    rect.left = SettingsScale(40);
    rect.top = SettingsScale(224);
    rect.right = SettingsScale(104);
    rect.bottom = SettingsScale(256);
    return rect;
}

static void PaintSettings(HWND window)
{
    PAINTSTRUCT paint;
    HDC dc = BeginPaint(window, &paint);

    RECT client;
    GetClientRect(window, &client);
    int width = client.right - client.left;
    int tabHeight = SettingsScale(SettingsTabHeight);
    int tabWidth = SettingsScale(SettingsTabWidth);

    HBRUSH backgroundBrush = SettingsBackgroundBrush != NULL
        ? SettingsBackgroundBrush : GetSysColorBrush(COLOR_BTNFACE);
    FillRect(dc, &client, backgroundBrush);

    // 选项卡底部分隔线
    HBRUSH dividerBrush = CreateSolidBrush(SettingsColors.Divider);
    RECT lineRect = { 0, tabHeight - SettingsScale(1), width, tabHeight };
    FillRect(dc, &lineRect, dividerBrush);

    COLORREF accentColor = GetConfiguredAccent(&SettingsConfig);
    const wchar_t* tabNames[2] = { L"界面", L"设置" };
    for (int index = 0; index < 2; index++) {
        RECT tabRect;
        tabRect.left = index * tabWidth;
        tabRect.top = 0;
        tabRect.right = tabRect.left + tabWidth;
        tabRect.bottom = tabHeight;
        BOOL active = index == SettingsTab;

        RECT fillRect = tabRect;
        fillRect.top = active ? SettingsScale(6) : SettingsScale(8);
        if (active) {
            HBRUSH activeBrush = CreateSolidBrush(SettingsColors.TabActive);
            FillRect(dc, &fillRect, activeBrush);
            DeleteObject(activeBrush);
            RECT underline = {
                fillRect.left + SettingsScale(18), tabHeight - SettingsScale(4),
                fillRect.right - SettingsScale(18), tabHeight
            };
            HBRUSH accentBrush = CreateSolidBrush(accentColor);
            FillRect(dc, &underline, accentBrush);
            DeleteObject(accentBrush);
        }

        SelectObject(dc, SettingsTabFont);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, active ? SettingsColors.Text : SettingsColors.Muted);
        RECT textRect = tabRect;
        textRect.top = active ? SettingsScale(6) : SettingsScale(8);
        textRect.bottom -= SettingsScale(2);
        DrawTextW(dc, tabNames[index], -1, &textRect, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    DeleteObject(dividerBrush);

    // 第 0 页：颜色预览色块
    if (SettingsTab == 0) {
        RECT swatch = GetAccentSwatchRect();
        HBRUSH accentBrush = CreateSolidBrush(accentColor);
        FillRect(dc, &swatch, accentBrush);
        DeleteObject(accentBrush);
        HBRUSH borderBrush = CreateSolidBrush(SettingsColors.Divider);
        FrameRect(dc, &swatch, borderBrush);
        DeleteObject(borderBrush);
    }

    EndPaint(window, &paint);
}

static BOOL ReadNumberEdit(HWND edit, int* value)
{
    if (edit == NULL || value == NULL) {
        return FALSE;
    }
    wchar_t text[32];
    text[0] = L'\0';
    GetWindowTextW(edit, text, ARRAYSIZE(text));
    if (text[0] == L'\0') {
        return FALSE;
    }
    wchar_t* end = NULL;
    long parsed = wcstol(text, &end, 10);
    if (end == text) {
        return FALSE;
    }
    *value = (int)parsed;
    return TRUE;
}

static void ConfirmSettings(HWND window)
{
    AppConfig updated = SettingsConfig;
    int comboIndex = EdgeComboControl != NULL
        ? (int)SendMessageW(EdgeComboControl, CB_GETCURSEL, 0, 0)
        : (int)updated.Edge;
    if (comboIndex >= DockEdgeLeft && comboIndex <= DockEdgeBottom) {
        updated.Edge = (DockEdge)comboIndex;
    }

    int value = 0;
    if (!ReadNumberEdit(PanelSizeEditControl, &value) || value < 160 || value > 1200) {
        MessageBoxW(window, L"面板厚度请输入 160 ~ 1200 之间的整数（像素）。", L"设置", MB_OK | MB_ICONINFORMATION);
        if (PanelSizeEditControl != NULL) {
            SetFocus(PanelSizeEditControl);
            SendMessageW(PanelSizeEditControl, EM_SETSEL, 0, -1);
        }
        return;
    }
    updated.PanelSize = value;

    if (!ReadNumberEdit(HideDelayEditControl, &value) || value < 0 || value > 5000) {
        MessageBoxW(window, L"隐藏延迟请输入 0 ~ 5000 之间的整数（毫秒）。", L"设置", MB_OK | MB_ICONINFORMATION);
        if (HideDelayEditControl != NULL) {
            SetFocus(HideDelayEditControl);
            SendMessageW(HideDelayEditControl, EM_SETSEL, 0, -1);
        }
        return;
    }
    updated.HideDelayMs = value;

    if (!ReadNumberEdit(AnimationEditControl, &value) || value < 0 || value > 1000) {
        MessageBoxW(window, L"动画时长请输入 0 ~ 1000 之间的整数（毫秒）。", L"设置", MB_OK | MB_ICONINFORMATION);
        if (AnimationEditControl != NULL) {
            SetFocus(AnimationEditControl);
            SendMessageW(AnimationEditControl, EM_SETSEL, 0, -1);
        }
        return;
    }
    updated.AnimationMs = value;

    updated.AutoHide = AutoHideCheckControl != NULL &&
        SendMessageW(AutoHideCheckControl, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1 : 0;

    HWND classicRadio = GetDlgItem(window, IdThemeClassic);
    HWND win7Radio = GetDlgItem(window, IdThemeWin7);
    HWND win11Radio = GetDlgItem(window, IdThemeWin11);
    if (classicRadio != NULL && SendMessageW(classicRadio, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        updated.Theme = ThemeClassic;
    } else if (win7Radio != NULL && SendMessageW(win7Radio, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        updated.Theme = ThemeWin7;
    } else if (win11Radio != NULL && SendMessageW(win11Radio, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        updated.Theme = ThemeWin11;
    }
    updated.AccentColor = SettingsConfig.AccentColor;

    // 系统集成：开机启动 / 桌面快捷方式（勾选则加入，取消勾选则移除）
    wchar_t exePath[MAX_PATH];
    exePath[0] = L'\0';
    DWORD exeLength = GetModuleFileNameW(NULL, exePath, (DWORD)ARRAYSIZE(exePath));
    if (exeLength == 0 || exeLength >= ARRAYSIZE(exePath)) {
        MessageBoxW(window, L"无法获取程序路径，系统集成设置未生效。", L"设置", MB_OK | MB_ICONWARNING);
        return;
    }
    BOOL enableAutoStart = AutoStartCheckControl != NULL &&
        SendMessageW(AutoStartCheckControl, BM_GETCHECK, 0, 0) == BST_CHECKED;
    BOOL enableDesktopShortcut = DesktopShortcutCheckControl != NULL &&
        SendMessageW(DesktopShortcutCheckControl, BM_GETCHECK, 0, 0) == BST_CHECKED;

    if (!SystemIntegrationSetAutoStart(exePath, enableAutoStart)) {
        MessageBoxW(window, L"设置随系统启动失败，请检查系统权限或注册表设置。", L"设置", MB_OK | MB_ICONWARNING);
        return;
    }
    if (!SystemIntegrationSetDesktopShortcut(exePath, enableDesktopShortcut)) {
        MessageBoxW(window, L"设置桌面快捷方式失败，请检查桌面目录或系统权限。", L"设置", MB_OK | MB_ICONWARNING);
        return;
    }
    LoggerInfo(L"系统集成设置：随系统启动=%ls，桌面快捷方式=%ls",
        enableAutoStart ? L"开启" : L"关闭", enableDesktopShortcut ? L"开启" : L"关闭");

    ConfigClamp(&updated);
    *SettingsResultConfig = updated;
    SettingsAccepted = TRUE;
    DestroyWindow(window);
}

static void PickAccentColor(HWND window)
{
    CHOOSECOLORW choose = { 0 };
    COLORREF customColors[16] = { 0 };
    choose.lStructSize = sizeof(choose);
    choose.hwndOwner = window;
    choose.rgbResult = GetConfiguredAccent(&SettingsConfig);
    choose.lpCustColors = customColors;
    choose.Flags = CC_FULLOPEN | CC_RGBINIT;
    if (ChooseColorW(&choose)) {
        int value = (int)(choose.rgbResult & 0xFFFFFF);
        if (value == 0) {
            value = 1; // 0 保留用于表示“跟随主题默认”
        }
        SettingsConfig.AccentColor = value;
        UpdateAccentLabel(window);
        RedrawWindow(window, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    }
}

// 恢复默认设置：把所有配置项与系统集成选项重置为默认值（点“确定”后生效）
static void RestoreDefaultSettings(HWND window)
{
    ConfigSetDefaults(&SettingsConfig);

    SettingsInitializing = TRUE;
    CheckRadioButton(window, IdThemeClassic, IdThemeWin11, IdThemeClassic + SettingsConfig.Theme);
    SettingsInitializing = FALSE;

    if (EdgeComboControl != NULL) {
        SendMessageW(EdgeComboControl, CB_SETCURSEL, (WPARAM)SettingsConfig.Edge, 0);
    }
    SetNumericText(PanelSizeEditControl, SettingsConfig.PanelSize);
    SetNumericText(HideDelayEditControl, SettingsConfig.HideDelayMs);
    SetNumericText(AnimationEditControl, SettingsConfig.AnimationMs);
    if (AutoHideCheckControl != NULL) {
        SendMessageW(AutoHideCheckControl, BM_SETCHECK, SettingsConfig.AutoHide ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (AutoStartCheckControl != NULL) {
        SendMessageW(AutoStartCheckControl, BM_SETCHECK, BST_UNCHECKED, 0);
    }
    if (DesktopShortcutCheckControl != NULL) {
        SendMessageW(DesktopShortcutCheckControl, BM_SETCHECK, BST_UNCHECKED, 0);
    }

    UpdateSettingsPalette();
    UpdateAccentLabel(window);
    RedrawWindow(window, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    LoggerInfo(L"设置窗体：已恢复默认设置（点击“确定”后生效）");
}

static LRESULT CALLBACK SettingsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_CREATE:
        CreateSettingsControls(window);
        return 0;

    case WM_PAINT:
        PaintSettings(window);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wParam, SettingsColors.Background);
        SetTextColor((HDC)wParam, SettingsColors.Text);
        return (LRESULT)(SettingsBackgroundBrush != NULL
            ? SettingsBackgroundBrush : GetSysColorBrush(COLOR_BTNFACE));

    case WM_CTLCOLOREDIT:
        SetBkColor((HDC)wParam, SettingsPanelColor);
        SetTextColor((HDC)wParam, SettingsColors.Text);
        return (LRESULT)(SettingsPanelBrush != NULL
            ? SettingsPanelBrush : GetSysColorBrush(COLOR_WINDOW));

    case WM_CTLCOLORLISTBOX:
        SetBkColor((HDC)wParam, SettingsPanelColor);
        SetTextColor((HDC)wParam, SettingsColors.Text);
        return (LRESULT)(SettingsPanelBrush != NULL
            ? SettingsPanelBrush : GetSysColorBrush(COLOR_WINDOW));

    case WM_LBUTTONDOWN: {
        int x = (int)(short)LOWORD(lParam);
        int y = (int)(short)HIWORD(lParam);
        if (y >= 0 && y < SettingsScale(SettingsTabHeight)) {
            int tab = x / SettingsScale(SettingsTabWidth);
            if (tab >= 0 && tab <= 1 && tab != SettingsTab) {
                SwitchSettingsTab(window, tab);
                FocusActiveTabControl(window);
            }
        }
        return 0;
    }

    case WM_COMMAND: {
        int id = LOWORD(wParam);
        if (id == IDOK) {
            ConfirmSettings(window);
            return 0;
        }
        if (id == IDCANCEL) {
            SettingsAccepted = FALSE;
            DestroyWindow(window);
            return 0;
        }
        if (id == IdThemeClassic || id == IdThemeWin7 || id == IdThemeWin11) {
            if (SettingsInitializing) {
                return 0; // 初始化 CheckRadioButton 触发的通知，不当作点击
            }
            SettingsConfig.Theme = id == IdThemeClassic ? ThemeClassic
                : id == IdThemeWin7 ? ThemeWin7 : ThemeWin11;
            SettingsInitializing = TRUE;
            CheckRadioButton(window, IdThemeClassic, IdThemeWin11, id);
            SettingsInitializing = FALSE;
            // 切换风格即时预览：设置窗体同步切换为当前主题配色
            UpdateSettingsPalette();
            UpdateAccentLabel(window);
            RedrawWindow(window, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            return 0;
        }
        if (id == IdPickColor) {
            PickAccentColor(window);
            return 0;
        }
        if (id == IdResetColor) {
            SettingsConfig.AccentColor = 0;
            UpdateSettingsPalette();
            UpdateAccentLabel(window);
            RedrawWindow(window, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
            return 0;
        }
        if (id == IdResetDefaults) {
            RestoreDefaultSettings(window);
            return 0;
        }
        break;
    }

    case WM_CLOSE:
        SettingsAccepted = FALSE;
        DestroyWindow(window);
        return 0;

    case WM_DESTROY:
        if (SettingsFont != NULL) {
            DeleteObject(SettingsFont);
            SettingsFont = NULL;
        }
        if (SettingsTabFont != NULL) {
            DeleteObject(SettingsTabFont);
            SettingsTabFont = NULL;
        }
        if (SettingsBackgroundBrush != NULL) {
            DeleteObject(SettingsBackgroundBrush);
            SettingsBackgroundBrush = NULL;
        }
        if (SettingsPanelBrush != NULL) {
            DeleteObject(SettingsPanelBrush);
            SettingsPanelBrush = NULL;
        }
        SettingsWindowHandle = NULL;
        AccentLabelControl = NULL;
        EdgeComboControl = NULL;
        PanelSizeEditControl = NULL;
        AutoHideCheckControl = NULL;
        HideDelayEditControl = NULL;
        AnimationEditControl = NULL;
        AutoStartCheckControl = NULL;
        DesktopShortcutCheckControl = NULL;
        Page0ControlCount = 0;
        Page1ControlCount = 0;
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

BOOL SettingsWindowShow(HINSTANCE instance, HWND owner, AppConfig* config)
{
    if (instance == NULL || config == NULL) {
        return FALSE;
    }

    if (!SettingsClassRegistered) {
        WNDCLASSEXW windowClass = { 0 };
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = SettingsWindowProc;
        windowClass.hInstance = instance;
        windowClass.hCursor = LoadCursorW(NULL, IDC_ARROW);
        windowClass.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        windowClass.lpszClassName = SettingsClassName;
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return FALSE;
        }
        SettingsClassRegistered = TRUE;
    }

    SettingsInstance = instance;
    SettingsAccepted = FALSE;
    SettingsResultConfig = config;
    SettingsConfig = *config;
    ConfigClamp(&SettingsConfig);
    SettingsTab = 0;
    Page0ControlCount = 0;
    Page1ControlCount = 0;
    AccentLabelControl = NULL;
    EdgeComboControl = NULL;
    PanelSizeEditControl = NULL;
    AutoHideCheckControl = NULL;
    HideDelayEditControl = NULL;
    AnimationEditControl = NULL;
    AutoStartCheckControl = NULL;
    DesktopShortcutCheckControl = NULL;

    SettingsDpi = DpiSupportGetForWindow(owner);
    if (SettingsDpi == 0) {
        SettingsDpi = SettingsBaseDpi;
    }

    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    DWORD exStyle = WS_EX_DLGMODALFRAME;
    RECT windowRect = { 0, 0, SettingsScale(SettingsClientWidth), SettingsScale(SettingsClientHeight) };
    AdjustWindowRectEx(&windowRect, style, FALSE, exStyle);
    int windowWidth = windowRect.right - windowRect.left;
    int windowHeight = windowRect.bottom - windowRect.top;

    // 居中显示在显示器工作区中间
    HMONITOR monitor = owner != NULL
        ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO monitorInfo = { 0 };
    monitorInfo.cbSize = sizeof(monitorInfo);
    int x = (GetSystemMetrics(SM_CXSCREEN) - windowWidth) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - windowHeight) / 2;
    if (monitor != NULL && GetMonitorInfoW(monitor, &monitorInfo)) {
        RECT work = monitorInfo.rcWork;
        x = work.left + ((work.right - work.left) - windowWidth) / 2;
        y = work.top + ((work.bottom - work.top) - windowHeight) / 2;
        if (x < work.left) {
            x = work.left;
        }
        if (y < work.top) {
            y = work.top;
        }
    }

    SettingsWindowHandle = CreateWindowExW(exStyle, SettingsClassName, L"设置", style,
        x, y, windowWidth, windowHeight, owner, NULL, instance, NULL);
    if (SettingsWindowHandle == NULL) {
        return FALSE;
    }

    SwitchSettingsTab(SettingsWindowHandle, 0);

    if (owner != NULL) {
        EnableWindow(owner, FALSE);
    }
    ShowWindow(SettingsWindowHandle, SW_SHOW);
    SetForegroundWindow(SettingsWindowHandle);
    HWND firstRadio = GetDlgItem(SettingsWindowHandle, IdThemeClassic + SettingsConfig.Theme);
    if (firstRadio != NULL) {
        // 单选框获得焦点时会向父窗口发送 BN_CLICKED 通知，这里屏蔽，避免覆盖当前已选中的风格
        SettingsInitializing = TRUE;
        SetFocus(firstRadio);
        SettingsInitializing = FALSE;
        // 恢复为当前配置对应的选中项
        SettingsInitializing = TRUE;
        CheckRadioButton(SettingsWindowHandle, IdThemeClassic, IdThemeWin11,
            IdThemeClassic + SettingsConfig.Theme);
        SettingsInitializing = FALSE;
    }

    MSG message;
    int messageResult = 1;
    while (IsWindow(SettingsWindowHandle) && (messageResult = GetMessageW(&message, NULL, 0, 0)) > 0) {
        // Ctrl+Tab / F6：键盘切换选项卡
        if (message.message == WM_KEYDOWN &&
            ((message.wParam == VK_F6) ||
             (message.wParam == VK_TAB && (GetKeyState(VK_CONTROL) & 0x8000) != 0))) {
            SwitchSettingsTab(SettingsWindowHandle, SettingsTab == 0 ? 1 : 0);
            FocusActiveTabControl(SettingsWindowHandle);
            continue;
        }
        if (!IsDialogMessageW(SettingsWindowHandle, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    if (IsWindow(SettingsWindowHandle)) {
        DestroyWindow(SettingsWindowHandle);
    }
    SettingsWindowHandle = NULL;

    if (owner != NULL) {
        EnableWindow(owner, TRUE);
        SetForegroundWindow(owner);
    }

    if (messageResult == 0) {
        PostQuitMessage((int)message.wParam);
        return FALSE;
    }
    if (messageResult < 0) {
        return FALSE;
    }
    return SettingsAccepted;
}
