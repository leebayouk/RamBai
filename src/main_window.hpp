#pragma once

#include "config.hpp"
#include "memory_engine.hpp"
#include "tray_icon.hpp"
#include "updater.hpp"

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <array>
#include <chrono>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace rambai {

inline constexpr wchar_t kShowWindowMsgName[] = L"RamBai_ShowWindow_Message";

class MainWindow {
public:
    MainWindow(MemoryEngine& engine, AppConfig& config, std::wstring ini_path);
    ~MainWindow();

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
        BtnSnowToggle,
        BtnSettingsToggle,
        BtnMinimize,
        BtnClose,
        BtnSafeClean,
        BtnDeepClean,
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
        Count
    };

    static constexpr size_t kControlCount = static_cast<size_t>(ControlId::Count);

    enum class ItemKind : uint8_t {
        Button,
        CompactButton,
        Checkbox,
        Toggle,
        WindowControl,
        BrandLogo
    };

    enum class ButtonIcon : uint8_t {
        None = 0,
        SafeClean,
        DeepClean,
        SettingsGear,
        Snowflake
    };

    struct UiItem {
        ControlId id = ControlId::None;
        RECT rect{};
        std::wstring label;
        ItemKind kind = ItemKind::Button;
        bool is_primary = false;
        bool is_danger_hover = false;
        bool checked = false;
        ButtonIcon icon = ButtonIcon::None;
    };

    struct TextFormatKey {
        int px_tenths = 0;
        int weight = 0;
        int h_align = 0;
        int v_align = 0;
        bool wrap = false;

        bool operator==(const TextFormatKey&) const noexcept = default;
    };

    struct TextFormatKeyHash {
        size_t operator()(const TextFormatKey& k) const noexcept {
            size_t h = static_cast<size_t>(k.px_tenths);
            h = h * 31u + static_cast<size_t>(k.weight);
            h = h * 31u + static_cast<size_t>(k.h_align);
            h = h * 31u + static_cast<size_t>(k.v_align);
            h = h * 31u + (k.wrap ? 1u : 0u);
            return h;
        }
    };

    struct TextWidthKeyView {
        int px_tenths = 0;
        int weight = 0;
        std::wstring_view text;
    };

    struct TextWidthKey {
        int px_tenths = 0;
        int weight = 0;
        std::wstring text;
    };

    struct TextWidthKeyHash {
        using is_transparent = void;

        size_t operator()(const TextWidthKey& k) const noexcept {
            return hash_parts(k.px_tenths, k.weight, k.text);
        }
        size_t operator()(const TextWidthKeyView& k) const noexcept {
            return hash_parts(k.px_tenths, k.weight, k.text);
        }

    private:
        static size_t hash_parts(int px_tenths, int weight, std::wstring_view text) noexcept {
            size_t h = static_cast<size_t>(px_tenths);
            h = h * 31u + static_cast<size_t>(weight);
            h = h * 31u + std::hash<std::wstring_view>{}(text);
            return h;
        }
    };

    struct TextWidthKeyEqual {
        using is_transparent = void;

        bool operator()(const TextWidthKey& a, const TextWidthKey& b) const noexcept {
            return a.px_tenths == b.px_tenths && a.weight == b.weight && a.text == b.text;
        }
        bool operator()(const TextWidthKey& a, const TextWidthKeyView& b) const noexcept {
            return a.px_tenths == b.px_tenths && a.weight == b.weight && a.text == b.text;
        }
        bool operator()(const TextWidthKeyView& a, const TextWidthKey& b) const noexcept {
            return a.px_tenths == b.px_tenths && a.weight == b.weight && a.text == b.text;
        }
    };

    struct Snowflake {
        float x = 0.0f;
        float y = 0.0f;
        float radius = 1.5f;
        float speed_y = 0.07f;
        float drift_amp = 0.014f;
        float drift_phase = 0.0f;
        float drift_freq = 1.2f;
        float alpha = 0.35f;
    };

    static constexpr size_t kSnowflakeCount = 28;

    struct UpdateBridge {
        std::mutex mu;
        HWND hwnd = nullptr;
    };

    static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
    LRESULT handle_message(UINT msg, WPARAM wparam, LPARAM lparam);

    bool init_d2d();
    void ensure_render_target();
    void reset_device_resources() noexcept;
    void ensure_backbuffer(HDC ref_dc, int w, int h);
    void release_backbuffer() noexcept;
    void apply_dark_mica_chrome();
    void update_dwm_border_color() noexcept;
    void update_window_region(int w, int h);
    void clamp_window_to_monitor();
    void refresh_accent_color() noexcept;
    void rebuild_layout();
    void switch_view(ViewMode next_view);
    [[nodiscard]] bool is_ui_active() const noexcept;
    [[nodiscard]] bool is_control_enabled(ControlId id) const noexcept;
    void clear_pointer_state() noexcept;
    void hide_to_tray();
    void show_from_tray();
    void refresh_telemetry();
    void refresh_top_processes();
    void update_tray_if_changed(bool force = false);
    bool evaluate_auto_clean(bool fullscreen_now);
    void set_eco_qos(bool enable) noexcept;
    void update_refresh_timer(bool background, bool force = false) noexcept;
    [[nodiscard]] static bool is_stepper_id(ControlId id) noexcept;
    void apply_stepper_click(ControlId id);
    void stop_stepper_repeat(bool flush_config) noexcept;
    [[nodiscard]] std::wstring_view tooltip_for_control(ControlId id) const noexcept;
    void stop_tooltip_timer() noexcept;
    [[nodiscard]] D2D1_COLOR_F target_state_color() const noexcept;
    void compute_memory_ratios(float& active_out, float& mod_out, float& standby_out) const noexcept;
    void init_snowflakes() noexcept;
    void step_snowflakes(float dt) noexcept;
    void paint_snow(ID2D1RenderTarget* rt, int w, int h);
    void refresh_cached_strings();
    [[nodiscard]] UINT snow_interval_ms() const noexcept;
    void sync_animation_targets(bool snap_immediately);
    void ensure_anim_timer(UINT interval_ms = 10);
    void stop_anim_timer() noexcept;
    void step_animations();
    [[nodiscard]] static size_t ctrl_idx(ControlId id) noexcept {
        const size_t idx = static_cast<size_t>(id);
        return (idx < kControlCount) ? idx : 0u;
    }
    [[nodiscard]] float pt_px(float pt) const noexcept {
        return pt * static_cast<float>(dpi_) / 72.0f;
    }
    IDWriteTextFormat* get_text_format(
        float font_px,
        DWRITE_FONT_WEIGHT weight,
        DWRITE_TEXT_ALIGNMENT h_align,
        DWRITE_PARAGRAPH_ALIGNMENT v_align,
        bool wrap
    );
    [[nodiscard]] float measure_text_width(
        std::wstring_view text,
        float font_px,
        DWRITE_FONT_WEIGHT weight
    );
    void draw_text(
        ID2D1RenderTarget* rt,
        std::wstring_view text,
        float font_px,
        DWRITE_FONT_WEIGHT weight,
        D2D1_RECT_F rect,
        D2D1_COLOR_F color,
        DWRITE_TEXT_ALIGNMENT h_align,
        DWRITE_PARAGRAPH_ALIGNMENT v_align = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        bool wrap = false
    );
    void fill_box(
        ID2D1RenderTarget* rt,
        D2D1_RECT_F rect,
        float radius,
        D2D1_COLOR_F fill,
        D2D1_COLOR_F border,
        float border_w = 1.0f
    );
    void draw_divider(ID2D1RenderTarget* rt, float x0, float x1, float y, D2D1_COLOR_F color);
    [[nodiscard]] std::wstring make_tray_tooltip() const;
    [[nodiscard]] std::wstring make_ready_status() const;
    [[nodiscard]] CleanOptions make_safe_options() const noexcept;
    void start_clean_async(const CleanOptions& opts, std::wstring tag, ControlId trigger_btn);
    void handle_trim_process(size_t index);
    bool handle_hotkey_capture(WPARAM vk);
    void start_update_check(bool silent);
    void start_update_install();
    void trim_self_working_set() const noexcept;
    void paint(HDC hdc);
    void paint_dashboard(ID2D1RenderTarget* rt, int w);
    void paint_settings(ID2D1RenderTarget* rt, int w);
    void paint_about(ID2D1RenderTarget* rt, int w);
    void paint_footer(ID2D1RenderTarget* rt, int w);
    void handle_click(ControlId id);
    ControlId hit_test(POINT pt) const noexcept;
    int sx(int logical_px) const noexcept;

    MemoryEngine& engine_;
    AppConfig& config_;
    std::wstring ini_path_;
    HWND hwnd_ = nullptr;
    UINT dpi_ = 96;
    UINT msg_taskbar_created_ = 0;
    UINT msg_show_window_ = 0;
    bool mica_enabled_ = false;
    bool dwm_rounded_ = false;
    ViewMode view_ = ViewMode::Dashboard;
    bool startup_enabled_ = false;
    bool capturing_hotkey_ = false;

    D2D1_COLOR_F accent_color_{};
    D2D1_COLOR_F accent_hover_color_{};

    Microsoft::WRL::ComPtr<ID2D1Factory> d2d_factory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwrite_factory_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dc_rt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> solid_brush_;
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> bg_grad_;
    int bg_grad_w_ = 0;
    int bg_grad_h_ = 0;
    Microsoft::WRL::ComPtr<ID2D1Layer> clip_layer_;
    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> bar_geom_;
    D2D1_RECT_F bar_geom_rc_{};
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> round_stroke_;
    std::unordered_map<TextFormatKey, Microsoft::WRL::ComPtr<IDWriteTextFormat>, TextFormatKeyHash> text_formats_;
    std::unordered_map<TextWidthKey, float, TextWidthKeyHash, TextWidthKeyEqual> text_width_cache_;
    std::wstring ui_font_family_ = L"Segoe UI";

    HDC back_dc_ = nullptr;
    HBITMAP back_bmp_ = nullptr;
    HGDIOBJ back_old_bmp_ = nullptr;
    void* back_bits_ = nullptr;
    int back_w_ = 0;
    int back_h_ = 0;

    MemorySnapshot snap_{};
    std::vector<ProcessMemoryEntry> top_processes_;
    size_t last_layout_proc_count_ = static_cast<size_t>(-1);
    int header_brand_right_ = 0;

    bool anim_timer_active_ = false;
    UINT anim_timer_interval_ = 0;
    bool anim_initialized_ = false;
    bool fullscreen_active_ = false;
    bool was_minimized_ = false;
    bool window_focused_ = true;
    bool eco_qos_enabled_ = false;
    bool refresh_timer_bg_ = false;
    bool stepper_repeat_active_ = false;
    bool stepper_repeat_fast_ = false;
    bool stepper_config_dirty_ = false;
    bool tooltip_timer_active_ = false;
    bool tooltip_visible_ = false;
    ControlId tooltip_id_ = ControlId::None;
    std::wstring_view tooltip_text_;
    std::array<Snowflake, kSnowflakeCount> snowflakes_{};

    std::wstring cached_meta_badge_;
    std::wstring cached_about_version_;
    std::wstring cached_used_total_;
    std::wstring cached_avail_;
    std::wstring cached_active_;
    std::wstring cached_standby_;
    std::wstring cached_free_;
    std::wstring cached_reclaimed_;
    std::array<std::wstring, 3> cached_proc_mem_{};
    std::wstring cached_pct_str_;
    uint32_t cached_pct_val_ = 999;
    std::wstring cached_step_ram_;
    std::wstring cached_step_standby_;
    std::wstring cached_step_free_;
    std::wstring cached_step_cooldown_;
    LARGE_INTEGER qpc_freq_{};
    LARGE_INTEGER last_anim_qpc_{};
    float anim_load_percent_ = 0.0f;
    float anim_active_ratio_ = 0.0f;
    float anim_modified_ratio_ = 0.0f;
    float anim_standby_ratio_ = 0.0f;
    float clean_flash_ = 0.0f;
    float clean_pulse_phase_ = 0.0f;
    DWORD trim_flash_pid_ = 0;
    float trim_flash_alpha_ = 0.0f;
    D2D1_COLOR_F anim_state_col_{};
    std::array<float, kControlCount> hover_anim_{};
    std::array<float, kControlCount> press_anim_{};
    std::array<float, kControlCount> toggle_anim_{};

    TrayIcon tray_{};
    uint32_t last_tray_pct_ = 999;
    uint32_t last_tray_thresh_ = 0;
    std::wstring last_tray_tooltip_;

    std::wstring status_line_;
    bool status_is_alert_ = false;
    std::chrono::steady_clock::time_point last_auto_clean_{};
    bool has_auto_cleaned_once_ = false;

    std::shared_ptr<UpdateBridge> update_bridge_ = std::make_shared<UpdateBridge>();
    UpdateInfo pending_update_{};
    bool update_busy_ = false;
    bool update_installing_ = false;
    bool update_silent_check_ = false;
    bool clean_busy_ = false;
    ControlId clean_trigger_btn_ = ControlId::None;
    std::thread clean_thread_;

    std::vector<UiItem> items_;
    ControlId hovered_id_ = ControlId::None;
    ControlId pressed_id_ = ControlId::None;
    bool mouse_tracked_ = false;
};

}  // namespace rambai
