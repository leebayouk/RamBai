#pragma once

#include "config.hpp"
#include "gdi_raii.hpp"
#include "memory_engine.hpp"
#include "tray_icon.hpp"
#include "updater.hpp"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace rambai {

class MainWindow {
public:
    MainWindow(MemoryEngine& engine, AppConfig& config, std::wstring ini_path);

    bool create(HINSTANCE instance, bool start_minimized);
    [[nodiscard]] HWND hwnd() const noexcept { return hwnd_; }

private:
    enum class ViewMode : uint8_t {
        Dashboard = 0,
        Settings,
        About
    };

    enum class ControlId : int {
        None = 0,
        BtnLogoAbout,
        BtnSettingsToggle,
        BtnMinimize,
        BtnClose,
        BtnSafeClean,
        BtnDeepClean,
        BtnProcProtect0,
        BtnProcProtect1,
        BtnProcProtect2,
        BtnProcTrim0,
        BtnProcTrim1,
        BtnProcTrim2,
        ChkWorkingSets,
        ChkFileCache,
        ChkModified,
        ChkStandby,
        ChkCombine,
        ChkRegistry,
        ChkAutoClean,
        ChkPauseFullscreen,
        BtnUpdate,
        BtnOpenIni,
        BtnBackDashboard,
        BtnOpenGitHub,
        BtnResetStats,
        BtnStepRamMinus,
        BtnStepRamPlus,
        BtnStepStandbyMinus,
        BtnStepStandbyPlus,
        BtnStepFreeMinus,
        BtnStepFreePlus,
        BtnStepCooldownMinus,
        BtnStepCooldownPlus,
        ChkAutoSafeOnly,
        ChkRunAtStartup,
        ChkStartMinimized,
        ChkLowPrioStandby,
        ChkAutoProtectForeground,
        ChkMinimizeOnClose,
        ChkSyncAccent,
        ChkAutoCheckUpdates,
        BtnHotkeyCapture,
        BtnClearExclusions,
        BtnExclChip0,
        BtnExclChip1,
        BtnExclChip2,
        BtnExclChip3,
        BtnExclChip4,
        BtnExclChip5
    };

    enum class ItemKind : uint8_t {
        Button,
        CompactButton,
        Chip,
        Checkbox,
        Toggle,
        WindowControl,
        BrandLogo
    };

    struct UiItem {
        ControlId id = ControlId::None;
        RECT rect{};
        std::wstring label;
        ItemKind kind = ItemKind::Button;
        bool is_primary = false;
        bool is_danger_hover = false;
        bool checked = false;
    };

    struct UpdateBridge {
        std::mutex mu;
        HWND hwnd = nullptr;
    };

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);

    bool init_d2d();
    void ensure_render_target();
    void apply_dark_mica_chrome();
    void refresh_accent_color() noexcept;
    void rebuild_layout();
    void switch_view(ViewMode next_view);
    void refresh_telemetry();
    void refresh_top_processes();
    void evaluate_auto_clean();
    [[nodiscard]] std::wstring make_tray_tooltip() const;
    [[nodiscard]] CleanOptions make_safe_options() const noexcept;
    void execute_clean(const CleanOptions& opts, const wchar_t* tag);
    void handle_trim_process(size_t index);
    void handle_toggle_protect_process(size_t index);
    void handle_remove_exclusion_chip(size_t index);
    bool handle_hotkey_capture(WPARAM vk);
    void start_update_check(bool silent);
    void start_update_install();
    void trim_self_working_set() const noexcept;
    void paint(HDC hdc);
    void paint_dashboard(ID2D1RenderTarget* rt, int w, int h);
    void paint_settings(ID2D1RenderTarget* rt, int w, int h);
    void paint_about(ID2D1RenderTarget* rt, int w, int h);
    void paint_status_bar(ID2D1RenderTarget* rt, int w);
    void handle_click(ControlId id);
    ControlId hit_test(POINT pt) const noexcept;
    int sx(int logical_px) const noexcept;

    MemoryEngine& engine_;
    AppConfig& config_;
    std::wstring ini_path_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    UINT msg_taskbar_created_ = 0;
    bool mica_enabled_ = false;
    ViewMode view_ = ViewMode::Dashboard;
    bool startup_enabled_ = false;
    bool capturing_hotkey_ = false;

    D2D1_COLOR_F accent_color_{};
    D2D1_COLOR_F accent_hover_color_{};

    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_factory_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dc_rt_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> round_stroke_;
    std::wstring ui_font_family_ = L"Segoe UI";

    MemorySnapshot snap_{};
    std::deque<uint32_t> load_history_;
    std::vector<ProcessMemoryEntry> top_processes_;
    uint64_t session_reclaimed_bytes_ = 0;
    uint32_t session_clean_count_ = 0;

    TrayIcon tray_{};
    std::wstring status_line_;
    bool status_is_alert_ = false;
    std::chrono::steady_clock::time_point last_auto_clean_{};
    bool has_auto_cleaned_once_ = false;

    std::shared_ptr<UpdateBridge> update_bridge_ = std::make_shared<UpdateBridge>();
    UpdateInfo pending_update_{};
    bool update_busy_ = false;
    bool update_silent_check_ = false;

    std::vector<UiItem> items_;
    ControlId hovered_id_ = ControlId::None;
    ControlId pressed_id_ = ControlId::None;
    bool mouse_tracked_ = false;
};

}  // namespace rambai
