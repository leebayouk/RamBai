#pragma once

#include "gdi_raii.hpp"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <shellapi.h>
#include <wrl/client.h>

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
    ~TrayIcon() noexcept { destroy(); }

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
    bool ensure_render_surface(int dim);
    void release_render_surface() noexcept;
    HICON render_percent_icon(uint32_t percent, uint32_t critical_threshold, bool* ok_out = nullptr);
    [[nodiscard]] int query_icon_dim() const noexcept;

    HWND owner_ = nullptr;
    ID2D1Factory* d2d_factory_ = nullptr;
    IDWriteFactory* dwrite_factory_ = nullptr;
    NOTIFYICONDATAW nid_{};
    gdi::UniqueIcon current_icon_{};
    uint32_t last_percent_ = 999;
    uint32_t last_threshold_ = 85;
    bool added_ = false;

    int surface_dim_ = 0;
    HDC mem_dc_ = nullptr;
    HBITMAP color_bmp_ = nullptr;
    HBITMAP mask_bmp_ = nullptr;
    void* color_bits_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> shadow_brush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> text_brush_;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> grad_ok_;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> grad_warn_;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> grad_crit_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt_single_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmt_double_;
};

}  // namespace rambai
