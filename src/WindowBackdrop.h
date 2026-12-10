#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dwmapi.h>

#pragma comment(lib, "dwmapi.lib")

namespace WindowBackdrop {

constexpr DWORD kDwmwaUseImmersiveDarkMode   = 20;
constexpr DWORD kDwmwaWindowCornerPreference = 33;
constexpr DWORD kDwmwaSystemBackdropType     = 38;
constexpr DWORD kDwmwaMicaEffectLegacy       = 1029;

constexpr DWORD kDwmwcpRound      = 2;
constexpr DWORD kDwmsbtMainWindow = 2;

inline bool EnableDarkMica(HWND hwnd) {
    if (!hwnd) return false;

    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd, kDwmwaUseImmersiveDarkMode, &dark, sizeof(dark));

    const DWORD cornerPref = kDwmwcpRound;
    DwmSetWindowAttribute(hwnd, kDwmwaWindowCornerPreference, &cornerPref, sizeof(cornerPref));

    const MARGINS margins{ -1, -1, -1, -1 };
    if (FAILED(DwmExtendFrameIntoClientArea(hwnd, &margins))) {
        return false;
    }

    const DWORD backdrop = kDwmsbtMainWindow;
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd, kDwmwaSystemBackdropType, &backdrop, sizeof(backdrop)))) {
        return true;
    }

    const BOOL legacyMica = TRUE;
    return SUCCEEDED(DwmSetWindowAttribute(hwnd, kDwmwaMicaEffectLegacy, &legacyMica, sizeof(legacyMica)));
}

inline RECT CalcInitialWindowRect(int clientWidthDip, int clientHeightDip, DWORD style, DWORD exStyle, UINT dpi) {
    RECT rc{
        0,
        0,
        MulDiv(clientWidthDip, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI),
        MulDiv(clientHeightDip, static_cast<int>(dpi), USER_DEFAULT_SCREEN_DPI)
    };
    AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, dpi);
    return rc;
}

} // namespace WindowBackdrop
