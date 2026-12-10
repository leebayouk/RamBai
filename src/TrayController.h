#pragma once

#include "GamingSafetyDetector.h"
#include "MemoryQuery.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <array>
#include <string>

enum TrayCommandId : UINT {
    ID_TRAY_OPEN          = 40001,
    ID_TRAY_CLEAN_NOW     = 40002,
    ID_TRAY_STATUS_INFO   = 40003,
    ID_TRAY_PAUSE_MANUAL  = 40004,
    ID_TRAY_GAMING_SAFETY = 40005,
    ID_TRAY_CHECK_UPDATE  = 40006,
    ID_TRAY_EXIT          = 40007
};

enum class TrayState : size_t {
    Active = 0,
    Paused = 1,
    HighPressure = 2,
    Updating = 3
};

struct TrayIconIds {
    UINT active = 0;
    UINT paused = 0;
    UINT highPressure = 0;
    UINT updating = 0;
};

class TrayController {
public:
    ~TrayController();

    static void EnableDarkContextMenus();

    bool Init(HWND hwnd, HINSTANCE hInst, UINT callbackMsg, const TrayIconIds& iconIds);
    void Shutdown();

    void Update(
        const MemorySnapshot& snap,
        const GamingSafetyStatus& safety,
        bool gamingSafetyEnabled,
        bool highPressure,
        int updateProgressPct = -1);

    bool HandleWindowMessage(UINT msg, WPARAM wParam, LPARAM lParam);
    void ShowContextMenu();

private:
    bool AddIcon();
    void ApplyNotifyIconUpdate(bool force);
    std::wstring FormatTooltip() const;
    TrayState ResolveState() const;

    static HICON LoadTrayIcon(HINSTANCE hInst, UINT resId);

    HWND hwnd_ = nullptr;
    UINT callbackMsg_ = 0;
    UINT taskbarCreatedMsg_ = 0;
    bool added_ = false;

    std::array<HICON, 4> icons_{};
    NOTIFYICONDATAW nid_{};

    MemorySnapshot lastSnap_{};
    GamingSafetyStatus lastSafety_{};
    bool gamingSafetyEnabled_ = true;
    bool highPressure_ = false;
    int updateProgressPct_ = -1;

    TrayState currentState_ = TrayState::Active;
    std::wstring currentTooltip_;
};
