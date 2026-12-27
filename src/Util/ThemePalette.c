#include "ThemePalette.h"

COLORREF ThemeMixColor(COLORREF from, COLORREF to, double ratio)
{
    int red = (int)(GetRValue(from) + (GetRValue(to) - GetRValue(from)) * ratio + 0.5);
    int green = (int)(GetGValue(from) + (GetGValue(to) - GetGValue(from)) * ratio + 0.5);
    int blue = (int)(GetBValue(from) + (GetBValue(to) - GetBValue(from)) * ratio + 0.5);
    return RGB(red, green, blue);
}

COLORREF ThemeDefaultAccent(int theme)
{
    switch ((ThemeStyle)theme) {
    case ThemeClassic:
        return RGB(16, 48, 120);
    case ThemeWin7:
        return RGB(28, 102, 176);
    case ThemeWin11:
    default:
        return RGB(0, 95, 184);
    }
}

void ThemePaletteBuild(const AppConfig* config, ThemePalette* palette)
{
    if (palette == NULL) {
        return;
    }
    int theme = config != NULL ? config->Theme : ThemeWin11;
    switch ((ThemeStyle)theme) {
    case ThemeClassic:
        palette->CornerRadius = 2;
        palette->TitleLight = FALSE;
        palette->WindowBackground = RGB(212, 208, 200);
        palette->WindowBackgroundBottom = RGB(200, 196, 188);
        palette->WindowBorder = RGB(110, 106, 98);
        palette->TitleBackground = RGB(22, 54, 128);
        palette->TitleBackgroundBottom = RGB(102, 150, 208);
        palette->TitleText = RGB(255, 255, 255);
        palette->TitleDivider = RGB(40, 56, 96);
        palette->AddButtonBackground = RGB(238, 235, 224);
        palette->AddButtonHover = RGB(255, 255, 255);
        palette->AddButtonText = RGB(0, 0, 0);
        palette->CardBackground = RGB(236, 233, 224);
        palette->CardBorder = RGB(166, 160, 148);
        palette->CardHoverBackground = RGB(250, 249, 245);
        palette->CardHoverBorder = RGB(70, 100, 160);
        palette->InfoText = RGB(0, 0, 0);
        palette->IconBackground = RGB(224, 220, 210);
        palette->AccentText = RGB(16, 48, 120);
        palette->EmptyText = RGB(118, 114, 106);
        palette->DeleteText = RGB(96, 92, 86);
        palette->DeleteHoverBackground = RGB(240, 208, 200);
        palette->DeleteHoverText = RGB(170, 34, 24);
        palette->ChevronText = RGB(84, 82, 78);
        palette->Track = RGB(194, 190, 182);
        palette->Thumb = RGB(160, 156, 148);
        palette->ThumbHover = RGB(112, 110, 104);
        palette->DialogBackground = RGB(212, 208, 200);
        palette->DialogPanel = RGB(236, 233, 224);
        palette->DialogDivider = RGB(166, 160, 148);
        palette->DialogText = RGB(0, 0, 0);
        palette->DialogMuted = RGB(96, 92, 86);
        break;
    case ThemeWin7:
        palette->CornerRadius = 6;
        palette->TitleLight = FALSE;
        palette->WindowBackground = RGB(240, 247, 253);
        palette->WindowBackgroundBottom = RGB(216, 232, 247);
        palette->WindowBorder = RGB(120, 160, 204);
        palette->TitleBackground = RGB(148, 196, 236);
        palette->TitleBackgroundBottom = RGB(74, 138, 200);
        palette->TitleText = RGB(255, 255, 255);
        palette->TitleDivider = RGB(58, 108, 156);
        palette->AddButtonBackground = RGB(82, 150, 214);
        palette->AddButtonHover = RGB(118, 178, 232);
        palette->AddButtonText = RGB(255, 255, 255);
        palette->CardBackground = RGB(255, 255, 255);
        palette->CardBorder = RGB(176, 204, 232);
        palette->CardHoverBackground = RGB(232, 244, 255);
        palette->CardHoverBorder = RGB(84, 146, 206);
        palette->InfoText = RGB(22, 38, 58);
        palette->IconBackground = RGB(216, 233, 250);
        palette->AccentText = RGB(28, 102, 176);
        palette->EmptyText = RGB(134, 150, 168);
        palette->DeleteText = RGB(122, 142, 166);
        palette->DeleteHoverBackground = RGB(250, 228, 228);
        palette->DeleteHoverText = RGB(200, 52, 52);
        palette->ChevronText = RGB(88, 124, 162);
        palette->Track = RGB(214, 230, 244);
        palette->Thumb = RGB(148, 178, 208);
        palette->ThumbHover = RGB(96, 142, 188);
        palette->DialogBackground = RGB(233, 242, 251);
        palette->DialogPanel = RGB(255, 255, 255);
        palette->DialogDivider = RGB(170, 200, 230);
        palette->DialogText = RGB(22, 38, 58);
        palette->DialogMuted = RGB(110, 134, 162);
        break;
    case ThemeWin11:
    default:
        palette->CornerRadius = 8;
        palette->TitleLight = TRUE;
        palette->WindowBackground = RGB(243, 243, 243);
        palette->WindowBackgroundBottom = RGB(243, 243, 243);
        palette->WindowBorder = RGB(225, 225, 225);
        palette->TitleBackground = RGB(243, 243, 243);
        palette->TitleBackgroundBottom = RGB(243, 243, 243);
        palette->TitleText = RGB(28, 28, 28);
        palette->TitleDivider = RGB(225, 225, 225);
        palette->AddButtonBackground = RGB(0, 103, 192);
        palette->AddButtonHover = RGB(24, 122, 204);
        palette->AddButtonText = RGB(255, 255, 255);
        palette->CardBackground = RGB(255, 255, 255);
        palette->CardBorder = RGB(229, 229, 229);
        palette->CardHoverBackground = RGB(240, 246, 252);
        palette->CardHoverBorder = RGB(180, 208, 238);
        palette->InfoText = RGB(28, 28, 28);
        palette->IconBackground = RGB(234, 243, 252);
        palette->AccentText = RGB(0, 95, 184);
        palette->EmptyText = RGB(122, 122, 122);
        palette->DeleteText = RGB(130, 130, 130);
        palette->DeleteHoverBackground = RGB(253, 232, 232);
        palette->DeleteHoverText = RGB(216, 44, 44);
        palette->ChevronText = RGB(108, 108, 108);
        palette->Track = RGB(226, 226, 226);
        palette->Thumb = RGB(178, 178, 178);
        palette->ThumbHover = RGB(128, 128, 128);
        palette->DialogBackground = RGB(243, 243, 243);
        palette->DialogPanel = RGB(255, 255, 255);
        palette->DialogDivider = RGB(225, 225, 225);
        palette->DialogText = RGB(28, 28, 28);
        palette->DialogMuted = RGB(110, 110, 110);
        break;
    }

    int accentValue = config != NULL ? (config->AccentColor & 0xFFFFFF) : 0;
    if (accentValue != 0) {
        COLORREF accent = (COLORREF)accentValue;
        COLORREF white = RGB(255, 255, 255);
        palette->AccentText = accent;
        palette->AddButtonBackground = accent;
        palette->AddButtonHover = ThemeMixColor(accent, white, 0.18);
        palette->AddButtonText = white;
        palette->IconBackground = ThemeMixColor(accent, white, 0.88);
        palette->CardHoverBackground = ThemeMixColor(accent, white, 0.92);
        palette->CardHoverBorder = ThemeMixColor(accent, white, 0.45);
        palette->Track = ThemeMixColor(accent, white, 0.90);
        palette->Thumb = ThemeMixColor(accent, white, 0.55);
        palette->ThumbHover = ThemeMixColor(accent, white, 0.35);
        if (!palette->TitleLight) {
            palette->TitleBackground = ThemeMixColor(accent, white, 0.30);
            palette->TitleBackgroundBottom = accent;
            palette->TitleDivider = ThemeMixColor(accent, RGB(0, 0, 0), 0.30);
        }
    }
}
