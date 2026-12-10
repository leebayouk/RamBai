#include "TrayController.h"
#include "TrayTooltipFormatter.h"
#include "version.h"

#include <commctrl.h>

#include <cstdio>

#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "shell32.lib")

namespace {

constexpr double kBytesPerGiB = 1024.0 * 1024.0 * 1024.0;

enum PreferredAppMode {
    Default = 0,
    AllowDark = 1,
    ForceDark = 2,
    ForceLight = 3
};

using SetPreferredAppModeFn = int(WINAPI*)(PreferredAppMode mode);
using FlushMenuThemesFn = void(WINAPI*)();

} // namespace

TrayController::~TrayController() {
    Shutdown();
}

void TrayController::EnableDarkContextMenus() {
    HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!uxtheme) return;

    auto setPreferredAppMode = reinterpret_cast<SetPreferredAppModeFn>(
        GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)));
    auto flushMenuThemes = reinterpret_cast<FlushMenuThemesFn>(
        GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)));

    if (setPreferredAppMode) {
        setPreferredAppMode(AllowDark);
    }
    if (flushMenuThemes) {
        flushMenuThemes();
    }

    FreeLibrary(uxtheme);
}

HICON TrayController::LoadTrayIcon(HINSTANCE hInst, UINT resId) {
    if (resId == 0) return nullptr;

    HICON icon = nullptr;
    if (SUCCEEDED(LoadIconMetric(hInst, MAKEINTRESOURCEW(resId), LIM_SMALL, &icon)) && icon) {
        return icon;
    }
    return static_cast<HICON>(LoadImageW(
        hInst, MAKEINTRESOURCEW(resId), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR));
}

bool TrayController::Init(HWND hwnd, HINSTANCE hInst, UINT callbackMsg, const TrayIconIds& iconIds) {
    if (!hwnd || !hInst) return false;

    Shutdown();

    hwnd_ = hwnd;
    callbackMsg_ = callbackMsg;
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    icons_[static_cast<size_t>(TrayState::Active)]       = LoadTrayIcon(hInst, iconIds.active);
    icons_[static_cast<size_t>(TrayState::Paused)]       = LoadTrayIcon(hInst, iconIds.paused);
    icons_[static_cast<size_t>(TrayState::HighPressure)] = LoadTrayIcon(hInst, iconIds.highPressure);
    icons_[static_cast<size_t>(TrayState::Updating)]     = LoadTrayIcon(hInst, iconIds.updating);

    HICON baseIcon = icons_[static_cast<size_t>(TrayState::Active)];
    if (!baseIcon) {
        baseIcon = LoadIconW(nullptr, IDI_APPLICATION);
        icons_[static_cast<size_t>(TrayState::Active)] = baseIcon;
    }

    currentState_ = TrayState::Active;
    currentTooltip_ = std::wstring(L"RamBai v") + RAMBAI_VERSION_WSTR;

    nid_ = {};
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = callbackMsg_;
    nid_.hIcon = baseIcon;
    wcsncpy_s(nid_.szTip, currentTooltip_.c_str(), _TRUNCATE);

    return AddIcon();
}

void TrayController::Shutdown() {
    if (added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        added_ = false;
    }

    for (HICON& icon : icons_) {
        if (icon) {
            DestroyIcon(icon);
            icon = nullptr;
        }
    }

    hwnd_ = nullptr;
}

bool TrayController::AddIcon() {
    if (!hwnd_) return false;
    added_ = (Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE);
    return added_;
}

void TrayController::Update(
    const MemorySnapshot& snap,
    const GamingSafetyStatus& safety,
    bool gamingSafetyEnabled,
    bool highPressure,
    int updateProgressPct)
{
    lastSnap_ = snap;
    lastSafety_ = safety;
    gamingSafetyEnabled_ = gamingSafetyEnabled;
    highPressure_ = highPressure;
    updateProgressPct_ = updateProgressPct;

    ApplyNotifyIconUpdate(false);
}

TrayState TrayController::ResolveState() const {
    if (updateProgressPct_ >= 0) return TrayState::Updating;
    if (highPressure_) return TrayState::HighPressure;
    if (lastSafety_.isPaused) return TrayState::Paused;
    return TrayState::Active;
}

std::wstring TrayController::FormatTooltip() const {
    return FormatTrayTooltip(
        RAMBAI_VERSION_WSTR,
        lastSnap_,
        lastSafety_,
        updateProgressPct_);
}

void TrayController::ApplyNotifyIconUpdate(bool force) {
    if (!added_) return;

    const TrayState nextState = ResolveState();
    const std::wstring nextTip = FormatTooltip();

    if (!force && nextState == currentState_ && nextTip == currentTooltip_) {
        return;
    }

    currentState_ = nextState;
    currentTooltip_ = nextTip;

    HICON stateIcon = icons_[static_cast<size_t>(currentState_)];
    nid_.hIcon = stateIcon ? stateIcon : icons_[static_cast<size_t>(TrayState::Active)];
    wcsncpy_s(nid_.szTip, currentTooltip_.c_str(), _TRUNCATE);

    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

bool TrayController::HandleWindowMessage(UINT msg, WPARAM /*wParam*/, LPARAM lParam) {
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        AddIcon();
        ApplyNotifyIconUpdate(true);
        return true;
    }

    if (msg != callbackMsg_) {
        return false;
    }

    switch (LOWORD(lParam)) {
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            PostMessageW(hwnd_, WM_COMMAND, MAKEWPARAM(ID_TRAY_OPEN, 0), 0);
            return true;

        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            ShowContextMenu();
            return true;

        default:
            return false;
    }
}

void TrayController::ShowContextMenu() {
    if (!hwnd_) return;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, ID_TRAY_OPEN, L"Open RamBai");
    SetMenuDefaultItem(menu, ID_TRAY_OPEN, FALSE);

    if (lastSnap_.hasDetailedBreakdown && lastSnap_.totalBytes > 0) {
        const double standbyGb = static_cast<double>(lastSnap_.standbyBytes) / kBytesPerGiB;
        wchar_t cleanLabel[64]{};
        swprintf_s(cleanLabel, L"Clean Now (%.1f GB Standby)", standbyGb);
        AppendMenuW(menu, MF_STRING, ID_TRAY_CLEAN_NOW, cleanLabel);
    } else {
        AppendMenuW(menu, MF_STRING, ID_TRAY_CLEAN_NOW, L"Clean Now");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    if (lastSafety_.isPaused && lastSafety_.reason != PauseReason::ManualPause) {
        std::wstring statusText = L"Paused: ";
        switch (lastSafety_.reason) {
            case PauseReason::FullscreenApi:
            case PauseReason::BorderlessFullscreen:
                statusText += lastSafety_.detail.empty()
                    ? L"Fullscreen app"
                    : TruncateTrayText(lastSafety_.detail, 24);
                break;
            case PauseReason::ExcludedProcess:
                statusText += TruncateTrayText(lastSafety_.detail, 24);
                break;
            case PauseReason::PostGameCooldown: {
                wchar_t cdBuf[48]{};
                swprintf_s(cdBuf, L"Cooldown (%us)", lastSafety_.cooldownRemainingSec);
                statusText += cdBuf;
                break;
            }
            default:
                statusText += L"Active";
                break;
        }
        AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, ID_TRAY_STATUS_INFO, statusText.c_str());
    }

    const UINT manualFlags = MF_STRING |
        ((lastSafety_.isPaused && lastSafety_.reason == PauseReason::ManualPause) ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(menu, manualFlags, ID_TRAY_PAUSE_MANUAL, L"Pause Auto-Clean");

    const UINT safetyFlags = MF_STRING | (gamingSafetyEnabled_ ? MF_CHECKED : MF_UNCHECKED);
    AppendMenuW(menu, safetyFlags, ID_TRAY_GAMING_SAFETY, L"Gaming Safety");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    if (updateProgressPct_ >= 0) {
        wchar_t updLabel[64]{};
        swprintf_s(updLabel, L"Downloading Update (%d%%)...", updateProgressPct_);
        AppendMenuW(menu, MF_STRING | MF_DISABLED | MF_GRAYED, ID_TRAY_CHECK_UPDATE, updLabel);
    } else {
        AppendMenuW(menu, MF_STRING, ID_TRAY_CHECK_UPDATE, L"Check for Updates");
    }

    AppendMenuW(menu, MF_STRING, ID_TRAY_EXIT, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);

    SetForegroundWindow(hwnd_);
    TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, hwnd_, nullptr);
    PostMessageW(hwnd_, WM_NULL, 0, 0);

    DestroyMenu(menu);
}
