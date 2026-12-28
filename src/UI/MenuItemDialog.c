#include "MenuItemDialog.h"
#include "DpiSupport.h"
#include "ShortcutResolver.h"
#include "ThemePalette.h"
#include <strsafe.h>
#include <wchar.h>
#include <commdlg.h>
#include <shlobj.h>

enum {
    DialogBaseDpi = 96,
    DialogClientWidth = 430,
    DialogNameOnlyHeight = 144,
    DialogWithCommandHeight = 212,
    DialogWithIconHeight = 228,
    DialogButtonWidth = 88,
    DialogButtonHeight = 32
};

enum {
    ControlIdNameLabel = 100,
    ControlIdIconTitle = 101,
    ControlIdNameEdit = 200,
    ControlIdCommandEdit = 201,
    ControlIdRadioProgram = 301,
    ControlIdRadioUrl = 302,
    ControlIdRadioFilePath = 303,
    ControlIdBrowse = 304,
    ControlIdIconBrowse = 305,
    ControlIdIconClear = 306,
    ControlIdIconLabel = 307,
    ControlIdRadioFolder = 308
};

enum {
    CommandKindProgram = 0,
    CommandKindUrl = 1,
    CommandKindFilePath = 2,
    CommandKindFolder = 3
};

static const wchar_t DialogClassName[] = L"LiuyToolsMenuItemDialog";

static BOOL DialogClassRegistered;
static HWND DialogWindow;
static HWND DialogNameEdit;
static HWND DialogCommandEdit;
static HWND DialogBrowseButton;
static HFONT DialogFont;
static BOOL DialogShowCommand;
static BOOL DialogShowIcon;
static int DialogCommandKind;
static BOOL DialogAccepted;
static UINT DialogDpi;
static wchar_t DialogTitleText[64];
static wchar_t DialogInitialName[MenuNameCapacity];
static wchar_t DialogInitialCommand[MenuPathCapacity];
static wchar_t DialogIconPath[MenuPathCapacity];
static wchar_t* DialogResultName;
static int DialogResultNameCapacity;
static wchar_t* DialogResultCommand;
static int DialogResultCommandCapacity;
static wchar_t* DialogResultIcon;
static int DialogResultIconCapacity;
static HWND DialogIconLabelControl;

// 与当前界面风格一致的弹窗配色（使用共享主题调色板）
static COLORREF DialogBackgroundColor = RGB(243, 243, 243);
static COLORREF DialogPanelColor = RGB(255, 255, 255);
static COLORREF DialogTextColor = RGB(28, 28, 28);
static HBRUSH DialogBackgroundBrush;
static HBRUSH DialogPanelBrush;

static void UpdateDialogPalette(const AppConfig* config)
{
    AppConfig defaultConfig;
    if (config == NULL) {
        ConfigSetDefaults(&defaultConfig);
        config = &defaultConfig;
    }
    ThemePalette palette;
    ThemePaletteBuild(config, &palette);
    DialogBackgroundColor = palette.DialogBackground;
    DialogPanelColor = palette.DialogPanel;
    DialogTextColor = palette.DialogText;
    if (DialogBackgroundBrush != NULL) {
        DeleteObject(DialogBackgroundBrush);
    }
    if (DialogPanelBrush != NULL) {
        DeleteObject(DialogPanelBrush);
    }
    DialogBackgroundBrush = CreateSolidBrush(DialogBackgroundColor);
    DialogPanelBrush = CreateSolidBrush(DialogPanelColor);
}

static void UpdateIconLabelText(void);

static int DialogScale(int logical)
{
    return MulDiv(logical, (int)DialogDpi, DialogBaseDpi);
}

static int GetDialogClientHeight(void)
{
    if (DialogShowCommand) {
        return DialogWithCommandHeight;
    }
    return DialogShowIcon ? DialogWithIconHeight : DialogNameOnlyHeight;
}

static LRESULT CALLBACK MenuItemDialogProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);

static HWND CreateControl(HWND parent, HINSTANCE instance, const wchar_t* className, const wchar_t* text,
    DWORD style, DWORD exStyle, int x, int y, int width, int height, int id)
{
    HWND control = CreateWindowExW(exStyle, className, text, WS_CHILD | WS_VISIBLE | style,
        DialogScale(x), DialogScale(y), DialogScale(width), DialogScale(height),
        parent, (HMENU)(INT_PTR)id, instance, NULL);
    if (control != NULL) {
        SendMessageW(control, WM_SETFONT, (WPARAM)DialogFont, TRUE);
    }
    return control;
}

static void CreateDialogControls(HWND window)
{
    HINSTANCE instance = (HINSTANCE)GetWindowLongPtrW(window, GWLP_HINSTANCE);
    const wchar_t* fontName = L"Microsoft YaHei UI";
    int margin = 18;
    int fieldWidth = DialogClientWidth - margin * 2;

    DialogFont = CreateFontW(-DialogScale(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
        DEFAULT_PITCH | FF_SWISS, fontName);

    CreateControl(window, instance, L"STATIC", L"名称", 0, 0, margin, 16, fieldWidth, 22, ControlIdNameLabel);
    DialogNameEdit = CreateControl(window, instance, L"EDIT", L"",
        WS_TABSTOP | ES_LEFT | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, margin, 40, fieldWidth, 30, ControlIdNameEdit);

    if (DialogShowCommand) {
        // 命令类型：程序 / 网址 / 文件路径
        CreateControl(window, instance, L"BUTTON", L"程序",
            WS_TABSTOP | WS_GROUP | BS_AUTORADIOBUTTON, 0, margin, 82, 70, 24, ControlIdRadioProgram);
        CreateControl(window, instance, L"BUTTON", L"网址",
            BS_AUTORADIOBUTTON, 0, margin + 80, 82, 70, 24, ControlIdRadioUrl);
        CreateControl(window, instance, L"BUTTON", L"文件路径",
            BS_AUTORADIOBUTTON, 0, margin + 160, 82, 110, 24, ControlIdRadioFilePath);
        CreateControl(window, instance, L"BUTTON", L"文件夹",
            BS_AUTORADIOBUTTON, 0, margin + 280, 82, 90, 24, ControlIdRadioFolder);

        int browseWidth = 78;
        int browseGap = 8;
        int commandWidth = fieldWidth - browseWidth - browseGap;
        DialogCommandEdit = CreateControl(window, instance, L"EDIT", L"",
            WS_TABSTOP | ES_LEFT | ES_AUTOHSCROLL, WS_EX_CLIENTEDGE, margin, 112, commandWidth, 30, ControlIdCommandEdit);
        DialogBrowseButton = CreateControl(window, instance, L"BUTTON", L"浏览...",
            WS_TABSTOP | BS_PUSHBUTTON, 0, margin + commandWidth + browseGap, 112, browseWidth, 30, ControlIdBrowse);

        DialogCommandKind = CommandKindProgram;
        CheckRadioButton(window, ControlIdRadioProgram, ControlIdRadioFolder, ControlIdRadioProgram);

        CreateControl(window, instance, L"BUTTON", L"确定", WS_TABSTOP | BS_DEFPUSHBUTTON, 0,
            DialogClientWidth - margin - DialogButtonWidth * 2 - 8, 164, DialogButtonWidth, DialogButtonHeight, IDOK);
        CreateControl(window, instance, L"BUTTON", L"取消", WS_TABSTOP | BS_PUSHBUTTON, 0,
            DialogClientWidth - margin - DialogButtonWidth, 164, DialogButtonWidth, DialogButtonHeight, IDCANCEL);
    } else {
        DialogCommandEdit = NULL;
        DialogBrowseButton = NULL;
        DialogIconLabelControl = NULL;
        if (DialogShowIcon) {
            CreateControl(window, instance, L"STATIC", L"菜单图标", 0, 0, margin, 82, fieldWidth, 22, ControlIdIconTitle);
            CreateControl(window, instance, L"BUTTON", L"选择图标...",
                WS_TABSTOP | BS_PUSHBUTTON, 0, margin, 106, 110, 30, ControlIdIconBrowse);
            CreateControl(window, instance, L"BUTTON", L"恢复默认",
                WS_TABSTOP | BS_PUSHBUTTON, 0, margin + 118, 106, 90, 30, ControlIdIconClear);
            DialogIconLabelControl = CreateControl(window, instance, L"STATIC", L"",
                SS_PATHELLIPSIS | SS_LEFT | SS_NOPREFIX, 0, margin, 144, fieldWidth, 22, ControlIdIconLabel);
        }
        int buttonTop = DialogShowIcon ? 180 : 92;
        CreateControl(window, instance, L"BUTTON", L"确定", WS_TABSTOP | BS_DEFPUSHBUTTON, 0,
            DialogClientWidth - margin - DialogButtonWidth * 2 - 8, buttonTop, DialogButtonWidth, DialogButtonHeight, IDOK);
        CreateControl(window, instance, L"BUTTON", L"取消", WS_TABSTOP | BS_PUSHBUTTON, 0,
            DialogClientWidth - margin - DialogButtonWidth, buttonTop, DialogButtonWidth, DialogButtonHeight, IDCANCEL);
    }

    if (DialogNameEdit != NULL) {
        SendMessageW(DialogNameEdit, EM_SETLIMITTEXT, (WPARAM)(MenuNameCapacity - 1), 0);
        SetWindowTextW(DialogNameEdit, DialogInitialName);
    }
    if (DialogCommandEdit != NULL) {
        SendMessageW(DialogCommandEdit, EM_SETLIMITTEXT, (WPARAM)(MenuPathCapacity - 1), 0);
        SetWindowTextW(DialogCommandEdit, DialogInitialCommand);
    }
    if (DialogBrowseButton != NULL) {
        EnableWindow(DialogBrowseButton, TRUE);
    }
    if (DialogShowIcon) {
        UpdateIconLabelText();
    }
}

static void UpdateIconLabelText(void)
{
    if (DialogIconLabelControl == NULL) {
        return;
    }
    if (DialogIconPath[0] == L'\0') {
        SetWindowTextW(DialogIconLabelControl, L"默认（使用名称首字）");
    } else {
        SetWindowTextW(DialogIconLabelControl, DialogIconPath);
    }
}

static void BrowseForIcon(HWND window)
{
    wchar_t filePath[MenuPathCapacity];
    StringCchCopyW(filePath, ARRAYSIZE(filePath), DialogIconPath);
    const wchar_t* filter = L"图标与程序 (*.ico;*.exe;*.dll;*.lnk;*.cpl;*.scr)\0*.ico;*.exe;*.dll;*.lnk;*.cpl;*.scr\0所有文件 (*.*)\0*.*\0";

    OPENFILENAMEW openFile = { 0 };
    openFile.lStructSize = sizeof(openFile);
    openFile.hwndOwner = window;
    openFile.lpstrFilter = filter;
    openFile.nFilterIndex = 1;
    openFile.lpstrFile = filePath;
    openFile.nMaxFile = ARRAYSIZE(filePath);
    openFile.lpstrTitle = L"选择菜单图标";
    openFile.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;

    if (GetOpenFileNameW(&openFile)) {
        StringCchCopyW(DialogIconPath, ARRAYSIZE(DialogIconPath), filePath);
        UpdateIconLabelText();
    }
}

static void BrowseForCommand(HWND window)
{
    if (DialogCommandEdit == NULL) {
        return;
    }
    if (DialogCommandKind == CommandKindFolder) {
        BROWSEINFOW browseInfo = { 0 };
        browseInfo.hwndOwner = window;
        browseInfo.lpszTitle = L"选择文件夹";
        browseInfo.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
        PIDLIST_ABSOLUTE folderPidl = SHBrowseForFolderW(&browseInfo);
        if (folderPidl != NULL) {
            wchar_t folderPath[MAX_PATH];
            folderPath[0] = L'\0';
            if (SHGetPathFromIDListW(folderPidl, folderPath)) {
                SetWindowTextW(DialogCommandEdit, folderPath);
                SendMessageW(DialogCommandEdit, EM_SETSEL, (WPARAM)0, (LPARAM)-1);
            }
            CoTaskMemFree(folderPidl);
        }
        return;
    }
    wchar_t filePath[MenuPathCapacity];
    filePath[0] = L'\0';

    const wchar_t* dialogTitle = L"选择文件";
    const wchar_t* filter = L"所有文件 (*.*)\0*.*\0程序与快捷方式 (*.exe;*.lnk)\0*.exe;*.lnk\0";
    if (DialogCommandKind == CommandKindProgram) {
        dialogTitle = L"选择程序或快捷方式";
        filter = L"程序与快捷方式 (*.exe;*.bat;*.cmd;*.com;*.scr;*.lnk)\0*.exe;*.bat;*.cmd;*.com;*.scr;*.lnk\0所有文件 (*.*)\0*.*\0";
    }

    OPENFILENAMEW openFile = { 0 };
    openFile.lStructSize = sizeof(openFile);
    openFile.hwndOwner = window;
    openFile.lpstrFilter = filter;
    openFile.nFilterIndex = 1;
    openFile.lpstrFile = filePath;
    openFile.nMaxFile = ARRAYSIZE(filePath);
    openFile.lpstrTitle = dialogTitle;
    openFile.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_HIDEREADONLY;

    if (GetOpenFileNameW(&openFile)) {
        // 选中快捷方式时直接填入目标路径（带参数），避免原快捷方式被删除后失效
        wchar_t resolvedPath[MenuPathCapacity];
        ResolveShortcutPath(filePath, resolvedPath, ARRAYSIZE(resolvedPath));
        SetWindowTextW(DialogCommandEdit, resolvedPath);
        SendMessageW(DialogCommandEdit, EM_SETSEL, (WPARAM)0, (LPARAM)-1);
    }
}

static void ConfirmDialog(HWND window)
{
    wchar_t nameText[MenuNameCapacity];
    wchar_t commandText[MenuPathCapacity];
    nameText[0] = L'\0';
    commandText[0] = L'\0';
    if (DialogNameEdit != NULL) {
        GetWindowTextW(DialogNameEdit, nameText, ARRAYSIZE(nameText));
    }
    if (DialogShowCommand && DialogCommandEdit != NULL) {
        GetWindowTextW(DialogCommandEdit, commandText, ARRAYSIZE(commandText));
    }

    const wchar_t* trimmedName = nameText;
    while (*trimmedName == L' ' || *trimmedName == L'\t') {
        trimmedName++;
    }
    if (*trimmedName == L'\0') {
        MessageBoxW(window, L"请输入名称。", DialogTitleText, MB_OK | MB_ICONINFORMATION);
        if (DialogNameEdit != NULL) {
            SetFocus(DialogNameEdit);
        }
        return;
    }

    wchar_t finalCommand[MenuPathCapacity];
    finalCommand[0] = L'\0';
    if (DialogShowCommand) {
        const wchar_t* trimmedCommand = commandText;
        while (*trimmedCommand == L' ' || *trimmedCommand == L'\t') {
            trimmedCommand++;
        }
        if (*trimmedCommand == L'\0') {
            MessageBoxW(window, L"请输入命令内容（程序、网址或文件路径）。", DialogTitleText, MB_OK | MB_ICONINFORMATION);
            if (DialogCommandEdit != NULL) {
                SetFocus(DialogCommandEdit);
            }
            return;
        }
        if (DialogCommandKind == CommandKindUrl && wcschr(trimmedCommand, L':') == NULL) {
            // 网址未写协议时默认补全 https://
            StringCchPrintfW(finalCommand, ARRAYSIZE(finalCommand), L"https://%ls", trimmedCommand);
        } else {
            StringCchCopyW(finalCommand, ARRAYSIZE(finalCommand), trimmedCommand);
        }
    }

    StringCchCopyW(DialogResultName, (size_t)DialogResultNameCapacity, trimmedName);
    StringCchCopyW(DialogResultCommand, (size_t)DialogResultCommandCapacity, finalCommand);
    if (DialogShowIcon && DialogResultIcon != NULL && DialogResultIconCapacity > 0) {
        StringCchCopyW(DialogResultIcon, (size_t)DialogResultIconCapacity, DialogIconPath);
    }
    DialogAccepted = TRUE;
    DestroyWindow(window);
}

static LRESULT CALLBACK MenuItemDialogProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_CREATE:
        DialogNameEdit = NULL;
        DialogCommandEdit = NULL;
        DialogBrowseButton = NULL;
        DialogIconLabelControl = NULL;
        CreateDialogControls(window);
        return 0;

    case WM_PAINT: {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(window, &paint);
        RECT client;
        GetClientRect(window, &client);
        FillRect(dc, &client, DialogBackgroundBrush != NULL
            ? DialogBackgroundBrush : GetSysColorBrush(COLOR_BTNFACE));
        EndPaint(window, &paint);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1;

    case WM_COMMAND: {
        int controlId = LOWORD(wParam);
        if (controlId == IDOK) {
            ConfirmDialog(window);
            return 0;
        }
        if (controlId == IDCANCEL) {
            DialogAccepted = FALSE;
            DestroyWindow(window);
            return 0;
        }
        if (DialogShowCommand) {
            if (controlId == ControlIdRadioProgram || controlId == ControlIdRadioUrl ||
                controlId == ControlIdRadioFilePath || controlId == ControlIdRadioFolder) {
                DialogCommandKind = controlId == ControlIdRadioProgram ? CommandKindProgram
                    : controlId == ControlIdRadioUrl ? CommandKindUrl
                    : controlId == ControlIdRadioFilePath ? CommandKindFilePath : CommandKindFolder;
                CheckRadioButton(window, ControlIdRadioProgram, ControlIdRadioFolder, controlId);
                if (DialogBrowseButton != NULL) {
                    EnableWindow(DialogBrowseButton, DialogCommandKind != CommandKindUrl);
                }
                return 0;
            }
            if (controlId == ControlIdBrowse) {
                BrowseForCommand(window);
                return 0;
            }
        } else if (DialogShowIcon) {
            if (controlId == ControlIdIconBrowse) {
                BrowseForIcon(window);
                return 0;
            }
            if (controlId == ControlIdIconClear) {
                DialogIconPath[0] = L'\0';
                UpdateIconLabelText();
                return 0;
            }
        }
        break;
    }

    case WM_CTLCOLORSTATIC:
        SetBkColor((HDC)wParam, DialogBackgroundColor);
        SetTextColor((HDC)wParam, DialogTextColor);
        return (LRESULT)(DialogBackgroundBrush != NULL
            ? DialogBackgroundBrush : GetSysColorBrush(COLOR_BTNFACE));

    case WM_CTLCOLOREDIT:
        SetBkColor((HDC)wParam, DialogPanelColor);
        SetTextColor((HDC)wParam, DialogTextColor);
        return (LRESULT)(DialogPanelBrush != NULL
            ? DialogPanelBrush : GetSysColorBrush(COLOR_WINDOW));

    case WM_CTLCOLORLISTBOX:
        SetBkColor((HDC)wParam, DialogPanelColor);
        SetTextColor((HDC)wParam, DialogTextColor);
        return (LRESULT)(DialogPanelBrush != NULL
            ? DialogPanelBrush : GetSysColorBrush(COLOR_WINDOW));

    case WM_CLOSE:
        DialogAccepted = FALSE;
        DestroyWindow(window);
        return 0;

    case WM_DESTROY:
        if (DialogFont != NULL) {
            DeleteObject(DialogFont);
            DialogFont = NULL;
        }
        DialogNameEdit = NULL;
        DialogCommandEdit = NULL;
        DialogBrowseButton = NULL;
        DialogIconLabelControl = NULL;
        if (DialogBackgroundBrush != NULL) {
            DeleteObject(DialogBackgroundBrush);
            DialogBackgroundBrush = NULL;
        }
        if (DialogPanelBrush != NULL) {
            DeleteObject(DialogPanelBrush);
            DialogPanelBrush = NULL;
        }
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

BOOL MenuItemDialogShow(HINSTANCE instance, HWND owner, const wchar_t* title, BOOL showCommand,
    wchar_t* nameBuffer, int nameCapacity, wchar_t* commandBuffer, int commandCapacity,
    wchar_t* iconBuffer, int iconCapacity, const AppConfig* styleConfig)
{
    if (instance == NULL || nameBuffer == NULL || nameCapacity <= 0 ||
        commandBuffer == NULL || commandCapacity <= 0) {
        return FALSE;
    }

    UpdateDialogPalette(styleConfig);

    if (!DialogClassRegistered) {
        WNDCLASSEXW windowClass = { 0 };
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = MenuItemDialogProc;
        windowClass.hInstance = instance;
        windowClass.hCursor = LoadCursorW(NULL, IDC_ARROW);
        windowClass.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
        windowClass.lpszClassName = DialogClassName;
        if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return FALSE;
        }
        DialogClassRegistered = TRUE;
    }

    DialogAccepted = FALSE;
    DialogShowCommand = showCommand;
    DialogShowIcon = !showCommand && iconBuffer != NULL && iconCapacity > 0;
    DialogCommandKind = CommandKindProgram;
    DialogResultName = nameBuffer;
    DialogResultNameCapacity = nameCapacity;
    DialogResultCommand = commandBuffer;
    DialogResultCommandCapacity = commandCapacity;
    DialogResultIcon = iconBuffer;
    DialogResultIconCapacity = iconCapacity;
    StringCchCopyW(DialogInitialName, ARRAYSIZE(DialogInitialName), nameBuffer);
    StringCchCopyW(DialogInitialCommand, ARRAYSIZE(DialogInitialCommand), commandBuffer);
    if (DialogShowIcon) {
        StringCchCopyW(DialogIconPath, ARRAYSIZE(DialogIconPath), iconBuffer);
    } else {
        DialogIconPath[0] = L'\0';
    }
    StringCchCopyW(DialogTitleText, ARRAYSIZE(DialogTitleText), title != NULL ? title : L"添加菜单");

    DialogDpi = DpiSupportGetForWindow(owner);
    if (DialogDpi == 0) {
        DialogDpi = DialogBaseDpi;
    }

    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
    DWORD exStyle = WS_EX_DLGMODALFRAME;
    RECT windowRect = { 0, 0, DialogScale(DialogClientWidth), DialogScale(GetDialogClientHeight()) };
    AdjustWindowRectEx(&windowRect, style, FALSE, exStyle);
    int windowWidth = windowRect.right - windowRect.left;
    int windowHeight = windowRect.bottom - windowRect.top;

    int x = (GetSystemMetrics(SM_CXSCREEN) - windowWidth) / 2;
    int y = (GetSystemMetrics(SM_CYSCREEN) - windowHeight) / 2;
    if (owner != NULL) {
        RECT ownerRect;
        if (GetWindowRect(owner, &ownerRect)) {
            x = ownerRect.left + ((ownerRect.right - ownerRect.left) - windowWidth) / 2;
            y = ownerRect.top + ((ownerRect.bottom - ownerRect.top) - windowHeight) / 2;
        }
    }
    // 面板贴近屏幕边缘时，防止对话框超出显示器工作区
    HMONITOR monitor = owner != NULL
        ? MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint((POINT){ 0, 0 }, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO monitorInfo = { 0 };
    monitorInfo.cbSize = sizeof(monitorInfo);
    if (monitor != NULL && GetMonitorInfoW(monitor, &monitorInfo)) {
        RECT work = monitorInfo.rcWork;
        if (x < work.left) {
            x = work.left;
        }
        if (y < work.top) {
            y = work.top;
        }
        if (x + windowWidth > work.right) {
            x = work.right - windowWidth;
        }
        if (y + windowHeight > work.bottom) {
            y = work.bottom - windowHeight;
        }
    }

    DialogWindow = CreateWindowExW(exStyle, DialogClassName, DialogTitleText, style,
        x, y, windowWidth, windowHeight, owner, NULL, instance, NULL);
    if (DialogWindow == NULL) {
        return FALSE;
    }

    if (owner != NULL) {
        EnableWindow(owner, FALSE);
    }
    ShowWindow(DialogWindow, SW_SHOW);
    SetForegroundWindow(DialogWindow);
    if (DialogNameEdit != NULL) {
        SetFocus(DialogNameEdit);
        SendMessageW(DialogNameEdit, EM_SETSEL, 0, -1);
    }

    MSG message;
    int messageResult = 1;
    while (IsWindow(DialogWindow) && (messageResult = GetMessageW(&message, NULL, 0, 0)) > 0) {
        if (!IsDialogMessageW(DialogWindow, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    if (IsWindow(DialogWindow)) {
        DestroyWindow(DialogWindow);
    }
    DialogWindow = NULL;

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
    return DialogAccepted;
}
