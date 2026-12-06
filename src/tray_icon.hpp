#pragma once

#include "gdi_raii.hpp"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <shellapi.h>

#include <cstdint>
#include <string>

namespace rambai {

constexpr UINT kMsgTrayIcon = WM_APP + 1;

enum TrayCommand : UINT {
    kCmdShowHide = 1001,
    kCmdSafeClean = 1002,
    kCmdDeepClean = 1003,
    kCmdToggleAuto = 1004,
    kCmdToggleLowPrioStandby = 1005,
    kCmdOpenSettings = 1006,
    kCmdCheckUpdate = 1007,
    kCmdOpenIni = 1008,
    kCmdExit = 1009
};

class TrayIcon {
public:
    bool create(
        HWND owner,
        ID2D1Factory* d2d_factory,
        IDWriteFactory* dwrite_factory,
        uint32_t initial_percent,
        uint32_t critical_threshold,
        const std::wstring& tooltip
    );
    void destroy() noexcept;
    void update(uint32_t percent, uint32_t critical_threshold, const std::wstring& tooltip);
    void refresh_icon();
    void show_context_menu(
        HWND owner,
        bool window_visible,
        bool auto_enabled,
        bool low_priority_standby_only,
        const std::wstring& update_label
    ) const;

private:
    HICON render_percent_icon(uint32_t percent, uint32_t critical_threshold) const;

    ID2D1Factory* d2d_factory_ = nullptr;
    IDWriteFactory* dwrite_factory_ = nullptr;
    NOTIFYICONDATAW nid_{};
    gdi::UniqueIcon current_icon_{};
    uint32_t last_percent_ = 999;
    uint32_t last_threshold_ = 85;
    bool added_ = false;
};

}  // namespace rambai
