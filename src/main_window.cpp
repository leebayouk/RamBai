#include "main_window.hpp"

#include "resource.hpp"
#include "version.hpp"

#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <numbers>
#include <thread>

namespace rambai {

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWindowClassName[] = L"RamBaiMainWindowClass";
constexpr UINT_PTR kTimerRefreshId = 1;
constexpr int kHotkeyId = 1;

constexpr UINT kMsgUpdateCheckDone = WM_APP + 10;
constexpr UINT kMsgUpdateInstallDone = WM_APP + 11;

constexpr int kLogicalWidth = 532;
constexpr int kLogicalHeight = 548;

constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmSystemBackdropType = 38;
constexpr DWORD kDwmCornerRound = 2;
constexpr DWORD kDwmBackdropMica = 2;
constexpr DWORD kDwmBackdropMicaAlt = 4;

float rf(int v) noexcept {
    return static_cast<float>(v);
}

D2D1_COLOR_F rgba(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) noexcept {
    return D2D1::ColorF(
        static_cast<float>(r) / 255.0f,
        static_cast<float>(g) / 255.0f,
        static_cast<float>(b) / 255.0f,
        a
    );
}

D2D1_RECT_F to_d2d_rect(const RECT& r) noexcept {
    return D2D1::RectF(rf(r.left), rf(r.top), rf(r.right), rf(r.bottom));
}

void fill_rounded_box(
    ID2D1RenderTarget* rt,
    D2D1_RECT_F rect,
    float radius,
    D2D1_COLOR_F fill,
    D2D1_COLOR_F border,
    float border_w = 1.0f
) {
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    ComPtr<ID2D1SolidColorBrush> fill_brush;
    if (fill.a > 0.0f && SUCCEEDED(rt->CreateSolidColorBrush(fill, &fill_brush))) {
        rt->FillRoundedRectangle(rr, fill_brush.Get());
    }
    ComPtr<ID2D1SolidColorBrush> border_brush;
    if (border.a > 0.0f && border_w > 0.0f && SUCCEEDED(rt->CreateSolidColorBrush(border, &border_brush))) {
        const D2D1_RECT_F inset = D2D1::RectF(
            rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f
        );
        rt->DrawRoundedRectangle(D2D1::RoundedRect(inset, radius, radius), border_brush.Get(), border_w);
    }
}

void draw_rambai_logo(ID2D1RenderTarget* rt, float x, float y, float s, bool highlighted) {
    const float pad = s * 0.04f;
    const float w = s - pad * 2.0f;
    const D2D1_RECT_F outer = D2D1::RectF(x + pad, y + pad, x + pad + w, y + pad + w);
    const float cr = s * 0.24f;

    const D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, rgba(28, 36, 54, 1.0f)},
        {1.0f, rgba(13, 17, 27, 1.0f)}
    };
    ComPtr<ID2D1GradientStopCollection> stop_coll;
    ComPtr<ID2D1LinearGradientBrush> bg_brush;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &stop_coll)) &&
        SUCCEEDED(rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(x, y), D2D1::Point2F(x + s, y + s)),
            stop_coll.Get(),
            &bg_brush
        ))) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(outer, cr, cr), bg_brush.Get());
    }

    ComPtr<ID2D1SolidColorBrush> border_brush;
    const D2D1_COLOR_F border_col = highlighted ? rgba(112, 196, 255, 1.0f) : rgba(66, 168, 255, 1.0f);
    if (SUCCEEDED(rt->CreateSolidColorBrush(border_col, &border_brush))) {
        rt->DrawRoundedRectangle(
            D2D1::RoundedRect(outer, cr, cr),
            border_brush.Get(),
            std::max(1.25f, s * 0.055f)
        );
    }

    const float chip_x = x + s * 0.20f;
    const float chip_y = y + s * 0.30f;
    const float chip_w = s * 0.60f;
    const float chip_h = s * 0.36f;
    ComPtr<ID2D1SolidColorBrush> chip_brush;
    if (SUCCEEDED(rt->CreateSolidColorBrush(rgba(68, 152, 255, 1.0f), &chip_brush))) {
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(chip_x, chip_y, chip_x + chip_w, chip_y + chip_h), s * 0.05f, s * 0.05f),
            chip_brush.Get()
        );
    }

    ComPtr<ID2D1SolidColorBrush> die_brush;
    if (SUCCEEDED(rt->CreateSolidColorBrush(rgba(16, 20, 30, 1.0f), &die_brush))) {
        const float die_w = chip_w * 0.22f;
        const float die_h = chip_h * 0.56f;
        const float die_y = chip_y + (chip_h - die_h) * 0.5f;
        for (int i = 0; i < 3; ++i) {
            const float die_x = chip_x + chip_w * (0.09f + static_cast<float>(i) * 0.30f);
            rt->FillRoundedRectangle(
                D2D1::RoundedRect(D2D1::RectF(die_x, die_y, die_x + die_w, die_y + die_h), s * 0.025f, s * 0.025f),
                die_brush.Get()
            );
        }
    }

    ComPtr<ID2D1SolidColorBrush> pin_brush;
    if (SUCCEEDED(rt->CreateSolidColorBrush(rgba(56, 218, 198, 1.0f), &pin_brush))) {
        const float pin_w = std::max(1.4f, s * 0.065f);
        const float pin_h = std::max(2.2f, s * 0.11f);
        const float pin_y = chip_y + chip_h + s * 0.045f;
        for (int i = 0; i < 5; ++i) {
            const float pin_x = chip_x + chip_w * (0.06f + static_cast<float>(i) * 0.205f);
            rt->FillRectangle(D2D1::RectF(pin_x, pin_y, pin_x + pin_w, pin_y + pin_h), pin_brush.Get());
        }
    }
}

void draw_dwrite_text(
    ID2D1RenderTarget* rt,
    IDWriteFactory* dwrite,
    const std::wstring& family,
    const std::wstring& text,
    float font_px,
    DWRITE_FONT_WEIGHT weight,
    D2D1_RECT_F rect,
    D2D1_COLOR_F color,
    DWRITE_TEXT_ALIGNMENT h_align,
    DWRITE_PARAGRAPH_ALIGNMENT v_align = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
    bool wrap = false
) {
    ComPtr<IDWriteTextFormat> fmt;
    if (FAILED(dwrite->CreateTextFormat(
            family.c_str(),
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            font_px,
            L"en-us",
            &fmt
        ))) {
        return;
    }

    fmt->SetTextAlignment(h_align);
    fmt->SetParagraphAlignment(v_align);
    fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    if (!wrap) {
        ComPtr<IDWriteInlineObject> trim_sign;
        if (SUCCEEDED(dwrite->CreateEllipsisTrimmingSign(fmt.Get(), &trim_sign))) {
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fmt->SetTrimming(&trimming, trim_sign.Get());
        }
    }

    ComPtr<ID2D1SolidColorBrush> brush;
    if (SUCCEEDED(rt->CreateSolidColorBrush(color, &brush))) {
        rt->DrawTextW(
            text.c_str(),
            static_cast<UINT32>(text.size()),
            fmt.Get(),
            rect,
            brush.Get(),
            D2D1_DRAW_TEXT_OPTIONS_CLIP
        );
    }
}

void draw_gauge_arc(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    ID2D1StrokeStyle* stroke_style,
    float cx,
    float cy,
    float radius,
    float thickness,
    uint32_t percent,
    D2D1_COLOR_F color
) {
    ComPtr<ID2D1SolidColorBrush> brush;
    if (FAILED(rt->CreateSolidColorBrush(color, &brush))) {
        return;
    }

    if (percent >= 100) {
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), brush.Get(), thickness);
        return;
    }
    if (percent == 0) {
        return;
    }

    const float sweep_deg = static_cast<float>(percent) * 3.6f;
    const float start_rad = -std::numbers::pi_v<float> * 0.5f;
    const float end_rad = start_rad + sweep_deg * (std::numbers::pi_v<float> / 180.0f);

    const D2D1_POINT_2F start_pt = D2D1::Point2F(cx + radius * std::cos(start_rad), cy + radius * std::sin(start_rad));
    const D2D1_POINT_2F end_pt = D2D1::Point2F(cx + radius * std::cos(end_rad), cy + radius * std::sin(end_rad));

    ComPtr<ID2D1PathGeometry> geom;
    ComPtr<ID2D1GeometrySink> sink;
    if (SUCCEEDED(factory->CreatePathGeometry(&geom)) && SUCCEEDED(geom->Open(&sink))) {
        sink->BeginFigure(start_pt, D2D1_FIGURE_BEGIN_HOLLOW);
        sink->AddArc(D2D1::ArcSegment(
            end_pt,
            D2D1::SizeF(radius, radius),
            0.0f,
            D2D1_SWEEP_DIRECTION_CLOCKWISE,
            sweep_deg > 180.0f ? D2D1_ARC_SIZE_LARGE : D2D1_ARC_SIZE_SMALL
        ));
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (SUCCEEDED(sink->Close())) {
            rt->DrawGeometry(geom.Get(), brush.Get(), thickness, stroke_style);
        }
    }
}

}  // namespace

MainWindow::MainWindow(MemoryEngine& engine, AppConfig& config, std::wstring ini_path)
    : engine_(engine),
      config_(config),
      ini_path_(std::move(ini_path)),
      status_line_(L"Ready  •  Global Shortcut: Control + Alt + R") {}

int MainWindow::sx(int logical_px) const noexcept {
    return MulDiv(logical_px, static_cast<int>(dpi_), 96);
}

bool MainWindow::init_d2d() {
    if (!d2d_factory_) {
        if (FAILED(D2D1CreateFactory(
                D2D1_FACTORY_TYPE_SINGLE_THREADED,
                __uuidof(ID2D1Factory),
                nullptr,
                reinterpret_cast<void**>(d2d_factory_.GetAddressOf())
            ))) {
            return false;
        }
    }

    if (!dwrite_factory_) {
        if (FAILED(DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(dwrite_factory_.GetAddressOf())
            ))) {
            return false;
        }

        ComPtr<IDWriteFontCollection> sys_fonts;
        if (SUCCEEDED(dwrite_factory_->GetSystemFontCollection(&sys_fonts))) {
            UINT32 idx = 0;
            BOOL exists = FALSE;
            if (SUCCEEDED(sys_fonts->FindFamilyName(L"Segoe UI Variable Text", &idx, &exists)) && exists) {
                ui_font_family_ = L"Segoe UI Variable Text";
            } else if (SUCCEEDED(sys_fonts->FindFamilyName(L"Segoe UI Variable", &idx, &exists)) && exists) {
                ui_font_family_ = L"Segoe UI Variable";
            } else {
                ui_font_family_ = L"Segoe UI";
            }
        }
    }

    if (!round_stroke_ && d2d_factory_) {
        const D2D1_STROKE_STYLE_PROPERTIES stroke_props = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND
        );
        d2d_factory_->CreateStrokeStyle(stroke_props, nullptr, 0, &round_stroke_);
    }

    ensure_render_target();
    return d2d_factory_ != nullptr && dwrite_factory_ != nullptr && dc_rt_ != nullptr;
}

void MainWindow::ensure_render_target() {
    if (dc_rt_ || !d2d_factory_ || !dwrite_factory_) {
        return;
    }

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT
    );

    if (SUCCEEDED(d2d_factory_->CreateDCRenderTarget(&props, &dc_rt_))) {
        dc_rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        dc_rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

        ComPtr<IDWriteRenderingParams> base_params;
        if (SUCCEEDED(dwrite_factory_->CreateRenderingParams(&base_params))) {
            ComPtr<IDWriteRenderingParams> crisp_params;
            const float boosted_contrast = std::min(1.0f, base_params->GetEnhancedContrast() + 0.45f);
            if (SUCCEEDED(dwrite_factory_->CreateCustomRenderingParams(
                    base_params->GetGamma(),
                    boosted_contrast,
                    base_params->GetClearTypeLevel(),
                    base_params->GetPixelGeometry(),
                    DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
                    &crisp_params
                ))) {
                dc_rt_->SetTextRenderingParams(crisp_params.Get());
            }
        }
    }
}

bool MainWindow::create(HINSTANCE instance, bool start_minimized) {
    if (!init_d2d()) {
        return false;
    }

    HICON big_icon = static_cast<HICON>(LoadImageW(
        instance,
        MAKEINTRESOURCEW(IDI_APP_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXICON),
        GetSystemMetrics(SM_CYICON),
        LR_DEFAULTCOLOR
    ));
    HICON small_icon = static_cast<HICON>(LoadImageW(
        instance,
        MAKEINTRESOURCEW(IDI_APP_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR
    ));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = &MainWindow::wnd_proc;
    wc.hInstance = instance;
    wc.hIcon = big_icon;
    wc.hIconSm = small_icon;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = nullptr;
    wc.lpszClassName = kWindowClassName;

    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }

    const DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    const int init_w = kLogicalWidth;
    const int init_h = kLogicalHeight;
    const int screen_w = GetSystemMetrics(SM_CXSCREEN);
    const int screen_h = GetSystemMetrics(SM_CYSCREEN);
    const int pos_x = std::max<int>(0, (screen_w - init_w) / 2);
    const int pos_y = std::max<int>(0, (screen_h - init_h) / 2);

    hwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        kWindowClassName,
        kAppName,
        style,
        pos_x,
        pos_y,
        init_w,
        init_h,
        nullptr,
        nullptr,
        instance,
        this
    );

    if (!hwnd_) {
        return false;
    }

    dpi_ = GetDpiForWindow(hwnd_);
    const int scaled_w = sx(kLogicalWidth);
    const int scaled_h = sx(kLogicalHeight);
    const int cx = std::max<int>(0, (screen_w - scaled_w) / 2);
    const int cy = std::max<int>(0, (screen_h - scaled_h) / 2);
    SetWindowPos(hwnd_, nullptr, cx, cy, scaled_w, scaled_h, SWP_NOZORDER | SWP_FRAMECHANGED);

    rebuild_layout();

    if (!start_minimized) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    } else {
        trim_self_working_set();
    }
    return true;
}

void MainWindow::apply_dark_mica_chrome() {
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));

    const DWORD corner = kDwmCornerRound;
    DwmSetWindowAttribute(hwnd_, kDwmWindowCornerPreference, &corner, sizeof(corner));

    const COLORREF border = RGB(68, 76, 94);
    DwmSetWindowAttribute(hwnd_, kDwmBorderColor, &border, sizeof(border));

    DWORD backdrop = kDwmBackdropMica;
    HRESULT hr = DwmSetWindowAttribute(hwnd_, kDwmSystemBackdropType, &backdrop, sizeof(backdrop));
    if (FAILED(hr)) {
        backdrop = kDwmBackdropMicaAlt;
        hr = DwmSetWindowAttribute(hwnd_, kDwmSystemBackdropType, &backdrop, sizeof(backdrop));
    }

    if (SUCCEEDED(hr)) {
        mica_enabled_ = true;
        const MARGINS margins{-1, -1, -1, -1};
        DwmExtendFrameIntoClientArea(hwnd_, &margins);
    } else {
        mica_enabled_ = false;
    }
}

void MainWindow::rebuild_layout() {
    items_.clear();

    const int w = sx(kLogicalWidth);
    const int pad = sx(20);
    const int full_w = w - pad * 2;
    const int gap = sx(12);
    const int half_w = (full_w - gap) / 2;

    // Large clickable brand logo area (top-left).
    items_.push_back({
        ControlId::BtnLogoAbout,
        {pad, sx(14), pad + sx(250), sx(60)},
        L"",
        ItemKind::BrandLogo,
        false,
        false,
        show_about_
    });

    // Frameless window controls (top-right).
    const int ctrl_y = sx(22);
    const int ctrl_h = sx(28);
    const int ctrl_w = sx(30);
    items_.push_back({
        ControlId::BtnMinimize,
        {w - pad - ctrl_w * 2 - sx(6), ctrl_y, w - pad - ctrl_w - sx(6), ctrl_y + ctrl_h},
        L"Minimize",
        ItemKind::WindowControl,
        false,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnClose,
        {w - pad - ctrl_w, ctrl_y, w - pad, ctrl_y + ctrl_h},
        L"Hide to System Tray",
        ItemKind::WindowControl,
        false,
        true,
        false
    });

    if (show_about_) {
        const int foot_btn_y = sx(490);
        const int foot_btn_h = sx(38);
        items_.push_back({
            ControlId::BtnOpenGitHub,
            {pad, foot_btn_y, pad + half_w, foot_btn_y + foot_btn_h},
            L"Open GitHub Repository",
            ItemKind::Button,
            false,
            false,
            false
        });
        items_.push_back({
            ControlId::BtnBackDashboard,
            {pad + half_w + gap, foot_btn_y, pad + full_w, foot_btn_y + foot_btn_h},
            L"Back to Dashboard",
            ItemKind::Button,
            true,
            false,
            false
        });
        return;
    }

    // Primary clean action buttons.
    const int btn_y = sx(242);
    const int btn_h = sx(40);
    items_.push_back({
        ControlId::BtnSafeClean,
        {pad, btn_y, pad + half_w, btn_y + btn_h},
        L"Safe Clean (Game-Friendly)",
        ItemKind::Button,
        true,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnDeepClean,
        {pad + half_w + gap, btn_y, pad + full_w, btn_y + btn_h},
        L"Deep Clean (Selected Targets)",
        ItemKind::Button,
        false,
        false,
        false
    });

    // Deep Clean targets inside card (2x3 grid).
    const int card_in_x = pad + sx(16);
    const int card_in_w = full_w - sx(32);
    const int col_gap = sx(14);
    const int col_w = (card_in_w - col_gap) / 2;
    const int chk_y0 = sx(324);
    const int chk_h = sx(24);
    const int chk_step = sx(26);

    auto add_chk = [&](ControlId id, int col, int row, const wchar_t* label, bool checked) {
        const int x = card_in_x + col * (col_w + col_gap);
        const int y = chk_y0 + row * chk_step;
        items_.push_back({id, {x, y, x + col_w, y + chk_h}, label, ItemKind::Checkbox, false, false, checked});
    };

    add_chk(ControlId::ChkWorkingSets, 0, 0, L"Working Sets", config_.deep_clean.working_sets);
    add_chk(ControlId::ChkFileCache, 1, 0, L"System File Cache", config_.deep_clean.system_file_cache);
    add_chk(ControlId::ChkModified, 0, 1, L"Modified Page List", config_.deep_clean.modified_list);
    add_chk(ControlId::ChkStandby, 1, 1, L"Standby Page List", config_.deep_clean.standby_list);
    add_chk(ControlId::ChkCombine, 0, 2, L"Combine Physical Pages", config_.deep_clean.combine_pages);
    add_chk(ControlId::ChkRegistry, 1, 2, L"Registry Cache", config_.deep_clean.registry_cache);

    // Smart Auto-Clean toggles inside lower card.
    const int tog_y = sx(426);
    items_.push_back({
        ControlId::ChkAutoClean,
        {card_in_x, tog_y, card_in_x + col_w, tog_y + chk_h},
        L"Smart Auto-Clean",
        ItemKind::Toggle,
        false,
        false,
        config_.auto_clean_enabled
    });
    items_.push_back({
        ControlId::ChkPauseFullscreen,
        {card_in_x + col_w + col_gap, tog_y, card_in_x + card_in_w, tog_y + chk_h},
        L"Pause in Fullscreen",
        ItemKind::Toggle,
        false,
        false,
        config_.pause_in_fullscreen
    });

    // Utility buttons inside Smart Auto-Clean card.
    const int util_y = sx(478);
    const int util_h = sx(26);
    const int ini_w = sx(132);
    const int upd_w = sx(152);

    std::wstring upd_label = L"Check for Updates";
    bool upd_primary = false;
    if (update_busy_) {
        upd_label = L"Checking Updates...";
    } else if (pending_update_.update_available) {
        std::wstring ver = pending_update_.latest_tag;
        if (!ver.empty() && (ver.front() == L'v' || ver.front() == L'V')) {
            ver.erase(ver.begin());
        }
        upd_label = L"Install Version " + ver;
        upd_primary = true;
    }

    items_.push_back({
        ControlId::BtnUpdate,
        {card_in_x + card_in_w - ini_w - sx(8) - upd_w, util_y, card_in_x + card_in_w - ini_w - sx(8), util_y + util_h},
        upd_label,
        ItemKind::Button,
        upd_primary,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnOpenIni,
        {card_in_x + card_in_w - ini_w, util_y, card_in_x + card_in_w, util_y + util_h},
        L"Edit Configuration",
        ItemKind::Button,
        false,
        false,
        false
    });
}

void MainWindow::refresh_telemetry() {
    snap_ = engine_.query_snapshot();

    const std::wstring tip = std::format(
        L"{} | Memory {}% | Standby {} | Free {}",
        kAppName,
        snap_.memory_load_percent,
        MemoryEngine::format_bytes(snap_.standby_bytes),
        MemoryEngine::format_bytes(snap_.free_zero_bytes)
    );
    tray_.update(snap_.memory_load_percent, tip);

    evaluate_auto_clean();

    if (IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::evaluate_auto_clean() {
    if (!config_.auto_clean_enabled) {
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (has_auto_cleaned_once_) {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::seconds>(now - last_auto_clean_).count();
        if (elapsed < static_cast<int64_t>(config_.auto_cooldown_seconds)) {
            return;
        }
    }

    if (config_.pause_in_fullscreen && MemoryEngine::is_fullscreen_app_active()) {
        return;
    }

    const uint64_t standby_mb = snap_.standby_bytes / (1024ULL * 1024ULL);
    const uint64_t free_mb = snap_.free_zero_bytes / (1024ULL * 1024ULL);

    const bool hit_ram = snap_.memory_load_percent >= config_.auto_ram_percent_threshold;
    const bool hit_standby_bug =
        snap_.has_kernel_lists &&
        standby_mb >= config_.auto_standby_mb_threshold &&
        free_mb <= config_.auto_free_mb_floor;

    if (hit_ram || hit_standby_bug) {
        last_auto_clean_ = now;
        has_auto_cleaned_once_ = true;
        const CleanOptions opts =
            config_.auto_clean_safe_only ? MemoryEngine::safe_preset() : config_.deep_clean;
        execute_clean(opts, hit_standby_bug ? L"Automatic Standby Clean" : L"Automatic Memory Clean");
    }
}

void MainWindow::execute_clean(const CleanOptions& opts, const wchar_t* tag) {
    const CleanReport rep = engine_.run_clean(opts);
    snap_ = engine_.query_snapshot();
    status_is_alert_ = (rep.steps_failed > 0);

    if (rep.steps_failed == 0) {
        status_line_ = std::format(
            L"{}: Available {}, Standby {} in {} milliseconds",
            tag,
            MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
            MemoryEngine::format_signed_mb(rep.standby_delta_bytes),
            rep.elapsed_ms
        );
    } else {
        status_line_ = std::format(
            L"{}: Available {} ({} succeeded, {} failed in {} milliseconds)",
            tag,
            MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
            rep.steps_succeeded,
            rep.steps_failed,
            rep.elapsed_ms
        );
    }

    if (IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::start_update_check(bool silent) {
    if (update_busy_) {
        return;
    }
    update_busy_ = true;
    update_silent_check_ = silent;
    if (!silent) {
        status_is_alert_ = false;
        status_line_ = L"Checking GitHub Releases for updates...";
    }
    rebuild_layout();
    if (IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    auto bridge = update_bridge_;
    const std::wstring repo = config_.update_repo;
    std::thread([bridge, repo]() {
        auto* result = new UpdateInfo(check_for_update(repo));
        std::lock_guard<std::mutex> lock(bridge->mu);
        if (!bridge->hwnd ||
            !PostMessageW(bridge->hwnd, kMsgUpdateCheckDone, 0, reinterpret_cast<LPARAM>(result))) {
            delete result;
        }
    }).detach();
}

void MainWindow::start_update_install() {
    if (update_busy_ || !pending_update_.update_available) {
        return;
    }
    update_busy_ = true;
    status_is_alert_ = false;
    status_line_ = L"Downloading update " + pending_update_.latest_tag + L"...";
    rebuild_layout();
    if (IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    auto bridge = update_bridge_;
    const UpdateInfo info = pending_update_;
    std::thread([bridge, info]() {
        auto* result = new UpdateInstallResult(download_and_install_update(info));
        std::lock_guard<std::mutex> lock(bridge->mu);
        if (!bridge->hwnd ||
            !PostMessageW(bridge->hwnd, kMsgUpdateInstallDone, 0, reinterpret_cast<LPARAM>(result))) {
            delete result;
        }
    }).detach();
}

void MainWindow::trim_self_working_set() const noexcept {
    EmptyWorkingSet(GetCurrentProcess());
}

MainWindow::ControlId MainWindow::hit_test(POINT pt) const noexcept {
    for (const auto& item : items_) {
        if (PtInRect(&item.rect, pt)) {
            return item.id;
        }
    }
    return ControlId::None;
}

void MainWindow::handle_click(ControlId id) {
    bool config_dirty = false;

    switch (id) {
        case ControlId::BtnLogoAbout:
            show_about_ = !show_about_;
            hovered_id_ = ControlId::None;
            pressed_id_ = ControlId::None;
            rebuild_layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        case ControlId::BtnBackDashboard:
            show_about_ = false;
            hovered_id_ = ControlId::None;
            pressed_id_ = ControlId::None;
            rebuild_layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        case ControlId::BtnOpenGitHub: {
            const std::wstring url = L"https://github.com/" + config_.update_repo;
            ShellExecuteW(hwnd_, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        case ControlId::BtnMinimize:
            ShowWindow(hwnd_, SW_MINIMIZE);
            break;
        case ControlId::BtnClose:
            ShowWindow(hwnd_, SW_HIDE);
            trim_self_working_set();
            break;
        case ControlId::BtnSafeClean:
            execute_clean(MemoryEngine::safe_preset(), L"Safe Clean");
            break;
        case ControlId::BtnDeepClean:
            execute_clean(config_.deep_clean, L"Deep Clean");
            break;
        case ControlId::ChkWorkingSets:
            config_.deep_clean.working_sets = !config_.deep_clean.working_sets;
            config_dirty = true;
            break;
        case ControlId::ChkFileCache:
            config_.deep_clean.system_file_cache = !config_.deep_clean.system_file_cache;
            config_dirty = true;
            break;
        case ControlId::ChkModified:
            config_.deep_clean.modified_list = !config_.deep_clean.modified_list;
            config_dirty = true;
            break;
        case ControlId::ChkStandby:
            config_.deep_clean.standby_list = !config_.deep_clean.standby_list;
            config_dirty = true;
            break;
        case ControlId::ChkCombine:
            config_.deep_clean.combine_pages = !config_.deep_clean.combine_pages;
            config_dirty = true;
            break;
        case ControlId::ChkRegistry:
            config_.deep_clean.registry_cache = !config_.deep_clean.registry_cache;
            config_dirty = true;
            break;
        case ControlId::ChkAutoClean:
            config_.auto_clean_enabled = !config_.auto_clean_enabled;
            config_dirty = true;
            break;
        case ControlId::ChkPauseFullscreen:
            config_.pause_in_fullscreen = !config_.pause_in_fullscreen;
            config_dirty = true;
            break;
        case ControlId::BtnUpdate:
            if (pending_update_.update_available) {
                start_update_install();
            } else {
                start_update_check(false);
            }
            break;
        case ControlId::BtnOpenIni:
            save_config(ini_path_, config_);
            ShellExecuteW(hwnd_, L"open", ini_path_.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        case ControlId::None:
            break;
    }

    if (config_dirty) {
        save_config(ini_path_, config_);
        rebuild_layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::paint(HDC hdc) {
    ensure_render_target();
    if (!dc_rt_) {
        return;
    }

    RECT client{};
    GetClientRect(hwnd_, &client);
    const int w = static_cast<int>(client.right - client.left);
    const int h = static_cast<int>(client.bottom - client.top);
    if (w <= 0 || h <= 0) {
        return;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    gdi::MemDC mem_dc(hdc);
    gdi::UniqueBitmap back_buf(CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0));
    if (!mem_dc || !back_buf || !bits) {
        return;
    }

    std::memset(bits, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    HGDIOBJ old_bmp = SelectObject(mem_dc.get(), back_buf.get());

    const RECT bind_rc{0, 0, w, h};
    if (SUCCEEDED(dc_rt_->BindDC(mem_dc.get(), &bind_rc))) {
        dc_rt_->BeginDraw();

        if (mica_enabled_) {
            // Subtle dark tint over Windows 11 Dark Mica so surfaces stay rich and legible.
            dc_rt_->Clear(rgba(14, 17, 24, 0.24f));
        } else {
            dc_rt_->Clear(rgba(16, 19, 26, 1.0f));
            const D2D1_GRADIENT_STOP bg_stops[2] = {
                {0.0f, rgba(24, 28, 38, 1.0f)},
                {1.0f, rgba(14, 16, 23, 1.0f)}
            };
            ComPtr<ID2D1GradientStopCollection> coll;
            ComPtr<ID2D1LinearGradientBrush> bg_grad;
            if (SUCCEEDED(dc_rt_->CreateGradientStopCollection(bg_stops, 2, &coll)) &&
                SUCCEEDED(dc_rt_->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(rf(w), rf(h))),
                    coll.Get(),
                    &bg_grad
                ))) {
                dc_rt_->FillRectangle(D2D1::RectF(0.0f, 0.0f, rf(w), rf(h)), bg_grad.Get());
            }
            ComPtr<ID2D1SolidColorBrush> border_br;
            if (SUCCEEDED(dc_rt_->CreateSolidColorBrush(rgba(58, 66, 84, 1.0f), &border_br))) {
                dc_rt_->DrawRectangle(D2D1::RectF(0.5f, 0.5f, rf(w) - 0.5f, rf(h) - 0.5f), border_br.Get(), 1.0f);
            }
        }

        const auto pt_px = [&](float pt) -> float {
            return pt * static_cast<float>(dpi_) / 72.0f;
        };

        const int pad = sx(20);
        const D2D1_COLOR_F col_text = rgba(246, 249, 254, 1.0f);
        const D2D1_COLOR_F col_sub = rgba(200, 210, 226, 1.0f);
        const D2D1_COLOR_F col_ok = rgba(70, 214, 142, 1.0f);
        const D2D1_COLOR_F col_warn = rgba(244, 182, 68, 1.0f);
        const D2D1_COLOR_F col_accent = rgba(68, 152, 255, 1.0f);

        // Large clickable brand logo + title + interactive hint pill (top-left).
        const bool logo_hot = (hovered_id_ == ControlId::BtnLogoAbout);
        const D2D1_RECT_F brand_rc = D2D1::RectF(rf(pad), rf(sx(14)), rf(pad + sx(250)), rf(sx(60)));
        if (logo_hot || show_about_) {
            fill_rounded_box(
                dc_rt_.Get(),
                brand_rc,
                rf(sx(10)),
                rgba(46, 56, 76, mica_enabled_ ? 0.65f : 0.85f),
                rgba(98, 174, 255, 0.45f)
            );
        }

        const float logo_sz = rf(sx(40));
        draw_rambai_logo(dc_rt_.Get(), rf(pad + sx(4)), rf(sx(17)), logo_sz, logo_hot || show_about_);

        draw_dwrite_text(
            dc_rt_.Get(),
            dwrite_factory_.Get(),
            ui_font_family_,
            kAppName,
            pt_px(13.5f),
            DWRITE_FONT_WEIGHT_BOLD,
            D2D1::RectF(rf(pad + sx(52)), rf(sx(16)), rf(pad + sx(244)), rf(sx(38))),
            col_text,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );

        const std::wstring brand_sub = show_about_
            ? std::format(L"Version {}  •  Click to Return", kAppVersionW)
            : std::format(L"Version {}  •  About RamBai", kAppVersionW);
        draw_dwrite_text(
            dc_rt_.Get(),
            dwrite_factory_.Get(),
            ui_font_family_,
            brand_sub,
            pt_px(8.5f),
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            D2D1::RectF(rf(pad + sx(52)), rf(sx(38)), rf(pad + sx(244)), rf(sx(56))),
            logo_hot ? col_accent : col_sub,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );

        // Privilege pill (top-right, left of window buttons).
        const bool ready = engine_.is_elevated() && engine_.has_profile_priv();
        const D2D1_COLOR_F badge_col = ready ? col_ok : col_warn;
        const D2D1_RECT_F priv_rc = D2D1::RectF(
            rf(w - pad - sx(184)),
            rf(sx(24)),
            rf(w - pad - sx(76)),
            rf(sx(48))
        );
        fill_rounded_box(
            dc_rt_.Get(),
            priv_rc,
            rf(sx(7)),
            D2D1::ColorF(badge_col.r, badge_col.g, badge_col.b, 0.16f),
            D2D1::ColorF(badge_col.r, badge_col.g, badge_col.b, 0.58f)
        );
        draw_dwrite_text(
            dc_rt_.Get(),
            dwrite_factory_.Get(),
            ui_font_family_,
            ready ? L"Administrator" : L"Limited Access",
            pt_px(8.5f),
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            priv_rc,
            badge_col,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );

        if (show_about_) {
            paint_about(dc_rt_.Get(), w, h);
        } else {
            paint_dashboard(dc_rt_.Get(), w, h);
        }

        // Render interactive controls (window buttons, buttons, checkboxes, toggles).
        const D2D1_COLOR_F col_card_border = rgba(255, 255, 255, 0.14f);
        const D2D1_COLOR_F col_accent_hover = rgba(96, 172, 255, 1.0f);
        const D2D1_COLOR_F col_btn = rgba(44, 51, 66, mica_enabled_ ? 0.88f : 0.96f);
        const D2D1_COLOR_F col_btn_hover = rgba(58, 67, 86, 0.96f);
        const D2D1_COLOR_F col_danger = rgba(214, 58, 64, 0.96f);

        for (const auto& item : items_) {
            if (item.kind == ItemKind::BrandLogo) {
                continue;
            }
            const bool hot = (item.id == hovered_id_);
            const D2D1_RECT_F r = to_d2d_rect(item.rect);

            if (item.kind == ItemKind::WindowControl) {
                if (hot) {
                    const D2D1_COLOR_F fill = item.is_danger_hover ? col_danger : col_btn_hover;
                    fill_rounded_box(dc_rt_.Get(), r, rf(sx(6)), fill, fill, 0.0f);
                }
                ComPtr<ID2D1SolidColorBrush> icon_brush;
                dc_rt_->CreateSolidColorBrush(hot ? rgba(255, 255, 255, 1.0f) : col_sub, &icon_brush);
                if (icon_brush) {
                    const float cx = (r.left + r.right) * 0.5f;
                    const float cy = (r.top + r.bottom) * 0.5f;
                    const float d = rf(sx(4));
                    if (item.id == ControlId::BtnMinimize) {
                        dc_rt_->DrawLine(D2D1::Point2F(cx - d, cy), D2D1::Point2F(cx + d, cy), icon_brush.Get(), 1.5f);
                    } else {
                        dc_rt_->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), icon_brush.Get(), 1.5f);
                        dc_rt_->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx - d, cy + d), icon_brush.Get(), 1.5f);
                    }
                }
            } else if (item.kind == ItemKind::Button) {
                const bool compact = (item.id == ControlId::BtnUpdate || item.id == ControlId::BtnOpenIni);
                const D2D1_COLOR_F fill = item.is_primary
                    ? (hot ? col_accent_hover : col_accent)
                    : (hot ? col_btn_hover : col_btn);
                const D2D1_COLOR_F border = item.is_primary ? rgba(255, 255, 255, 0.28f) : col_card_border;
                fill_rounded_box(dc_rt_.Get(), r, rf(sx(compact ? 7 : 9)), fill, border);
                draw_dwrite_text(
                    dc_rt_.Get(),
                    dwrite_factory_.Get(),
                    ui_font_family_,
                    item.label,
                    pt_px(compact ? 8.5f : 9.5f),
                    DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    r,
                    col_text,
                    DWRITE_TEXT_ALIGNMENT_CENTER
                );
            } else if (item.kind == ItemKind::Checkbox) {
                const float box = rf(sx(16));
                const float by = r.top + ((r.bottom - r.top) - box) * 0.5f;
                const D2D1_RECT_F br = D2D1::RectF(r.left, by, r.left + box, by + box);
                fill_rounded_box(
                    dc_rt_.Get(),
                    br,
                    rf(sx(4)),
                    item.checked ? col_accent : rgba(20, 24, 34, 0.85f),
                    (hot || item.checked) ? col_accent : rgba(255, 255, 255, 0.34f)
                );
                if (item.checked) {
                    ComPtr<ID2D1SolidColorBrush> chk_brush;
                    dc_rt_->CreateSolidColorBrush(rgba(255, 255, 255, 1.0f), &chk_brush);
                    if (chk_brush) {
                        const float sw = std::max(1.8f, rf(sx(2)) * 0.9f);
                        const D2D1_POINT_2F p0 = D2D1::Point2F(br.left + box * 0.22f, br.top + box * 0.52f);
                        const D2D1_POINT_2F p1 = D2D1::Point2F(br.left + box * 0.43f, br.top + box * 0.74f);
                        const D2D1_POINT_2F p2 = D2D1::Point2F(br.left + box * 0.80f, br.top + box * 0.28f);
                        dc_rt_->DrawLine(p0, p1, chk_brush.Get(), sw, round_stroke_.Get());
                        dc_rt_->DrawLine(p1, p2, chk_brush.Get(), sw, round_stroke_.Get());
                    }
                }
                draw_dwrite_text(
                    dc_rt_.Get(),
                    dwrite_factory_.Get(),
                    ui_font_family_,
                    item.label,
                    pt_px(9.5f),
                    DWRITE_FONT_WEIGHT_NORMAL,
                    D2D1::RectF(br.right + rf(sx(9)), r.top, r.right, r.bottom),
                    hot ? col_text : rgba(232, 238, 248, 1.0f),
                    DWRITE_TEXT_ALIGNMENT_LEADING
                );
            } else if (item.kind == ItemKind::Toggle) {
                const float tw = rf(sx(32));
                const float th = rf(sx(17));
                const float ty = r.top + ((r.bottom - r.top) - th) * 0.5f;
                const D2D1_RECT_F tr = D2D1::RectF(r.left, ty, r.left + tw, ty + th);
                fill_rounded_box(
                    dc_rt_.Get(),
                    tr,
                    th * 0.5f,
                    item.checked ? col_accent : rgba(46, 54, 70, 0.90f),
                    (hot || item.checked) ? col_accent : rgba(255, 255, 255, 0.30f)
                );
                const float knob_r = (th - rf(sx(5))) * 0.5f;
                const float kx = item.checked ? (tr.right - rf(sx(3)) - knob_r) : (tr.left + rf(sx(3)) + knob_r);
                const float ky = (tr.top + tr.bottom) * 0.5f;
                ComPtr<ID2D1SolidColorBrush> knob_brush;
                if (SUCCEEDED(dc_rt_->CreateSolidColorBrush(rgba(248, 250, 255, 1.0f), &knob_brush))) {
                    dc_rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kx, ky), knob_r, knob_r), knob_brush.Get());
                }
                draw_dwrite_text(
                    dc_rt_.Get(),
                    dwrite_factory_.Get(),
                    ui_font_family_,
                    item.label,
                    pt_px(9.5f),
                    DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    D2D1::RectF(tr.right + rf(sx(10)), r.top, r.right, r.bottom),
                    hot ? col_text : rgba(236, 241, 250, 1.0f),
                    DWRITE_TEXT_ALIGNMENT_LEADING
                );
            }
        }

        if (dc_rt_->EndDraw() == D2DERR_RECREATE_TARGET) {
            dc_rt_.Reset();
        }
    }

    BitBlt(hdc, 0, 0, w, h, mem_dc.get(), 0, 0, SRCCOPY);
    SelectObject(mem_dc.get(), old_bmp);
}

void MainWindow::paint_dashboard(ID2D1RenderTarget* rt, int w, int h) {
    (void)h;
    const auto pt_px = [&](float pt) -> float {
        return pt * static_cast<float>(dpi_) / 72.0f;
    };

    const int pad = sx(20);
    const float card_r = rf(sx(12));
    const D2D1_COLOR_F col_card = rgba(26, 30, 40, mica_enabled_ ? 0.86f : 0.96f);
    const D2D1_COLOR_F col_card_border = rgba(255, 255, 255, 0.13f);
    const D2D1_COLOR_F col_text = rgba(246, 249, 254, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(202, 212, 228, 1.0f);
    const D2D1_COLOR_F col_active = rgba(68, 154, 255, 1.0f);
    const D2D1_COLOR_F col_modified = rgba(242, 180, 64, 1.0f);
    const D2D1_COLOR_F col_standby = rgba(52, 206, 190, 1.0f);
    const D2D1_COLOR_F col_free_dot = rgba(124, 138, 162, 1.0f);
    const D2D1_COLOR_F col_track = rgba(16, 20, 28, 0.92f);
    const D2D1_COLOR_F col_ok = rgba(70, 214, 142, 1.0f);
    const D2D1_COLOR_F col_warn = rgba(244, 182, 68, 1.0f);

    // Hero telemetry card.
    const D2D1_RECT_F hero = D2D1::RectF(rf(pad), rf(sx(68)), rf(w - pad), rf(sx(230)));
    fill_rounded_box(rt, hero, card_r, col_card, col_card_border);

    // Circular memory ring gauge.
    const float ring_r = rf(sx(38));
    const float ring_cx = hero.left + rf(sx(58));
    const float ring_cy = hero.top + rf(sx(56));
    const float ring_thick = rf(sx(7));

    ComPtr<ID2D1SolidColorBrush> track_brush;
    if (SUCCEEDED(rt->CreateSolidColorBrush(col_track, &track_brush))) {
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(ring_cx, ring_cy), ring_r, ring_r), track_brush.Get(), ring_thick);
    }

    D2D1_COLOR_F ring_col = col_active;
    if (snap_.memory_load_percent >= 85) {
        ring_col = rgba(232, 78, 84, 1.0f);
    } else if (snap_.memory_load_percent >= 70) {
        ring_col = col_warn;
    }
    draw_gauge_arc(
        d2d_factory_.Get(),
        rt,
        round_stroke_.Get(),
        ring_cx,
        ring_cy,
        ring_r,
        ring_thick,
        snap_.memory_load_percent,
        ring_col
    );

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        std::format(L"{}%", snap_.memory_load_percent),
        pt_px(16.5f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(ring_cx - ring_r, ring_cy - rf(sx(20)), ring_cx + ring_r, ring_cy + rf(sx(4))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_CENTER
    );
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        L"Memory",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(ring_cx - ring_r, ring_cy + rf(sx(4)), ring_cx + ring_r, ring_cy + rf(sx(20))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_CENTER
    );

    // Physical memory metrics (right of gauge).
    const float info_x = hero.left + rf(sx(118));
    const float info_r = hero.right - rf(sx(16));

    const uint64_t used_phys =
        (snap_.total_phys_bytes >= snap_.avail_phys_bytes)
            ? (snap_.total_phys_bytes - snap_.avail_phys_bytes)
            : 0;

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        std::format(
            L"{} of {} Used",
            MemoryEngine::format_bytes(used_phys),
            MemoryEngine::format_bytes(snap_.total_phys_bytes)
        ),
        pt_px(12.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(info_x, hero.top + rf(sx(18)), info_r, hero.top + rf(sx(40))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        std::format(L"Available Memory: {}", MemoryEngine::format_bytes(snap_.avail_phys_bytes)),
        pt_px(9.5f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(info_x, hero.top + rf(sx(44)), info_r, hero.top + rf(sx(64))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring cache_str = snap_.has_file_cache
        ? std::format(L"System File Cache: {}", MemoryEngine::format_bytes(snap_.file_cache_bytes))
        : L"System File Cache: Unavailable";
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        cache_str,
        pt_px(9.5f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(info_x, hero.top + rf(sx(66)), info_r, hero.top + rf(sx(86))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Segmented kernel memory pill bar.
    const D2D1_RECT_F bar_rc = D2D1::RectF(
        hero.left + rf(sx(18)),
        hero.top + rf(sx(106)),
        hero.right - rf(sx(18)),
        hero.top + rf(sx(116))
    );
    const float bar_r = (bar_rc.bottom - bar_rc.top) * 0.5f;
    fill_rounded_box(rt, bar_rc, bar_r, col_track, rgba(255, 255, 255, 0.08f), 1.0f);

    if (snap_.total_phys_bytes > 0) {
        ComPtr<ID2D1RoundedRectangleGeometry> bar_geom;
        ComPtr<ID2D1Layer> bar_layer;
        if (SUCCEEDED(d2d_factory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bar_rc, bar_r, bar_r), &bar_geom)) &&
            SUCCEEDED(rt->CreateLayer(nullptr, &bar_layer))) {
            rt->PushLayer(D2D1::LayerParameters(bar_rc, bar_geom.Get()), bar_layer.Get());
            float bx = bar_rc.left;
            const float bar_w = bar_rc.right - bar_rc.left;
            const auto draw_seg = [&](uint64_t bytes, D2D1_COLOR_F col) {
                const float seg_w = static_cast<float>(
                    (static_cast<double>(bytes) / static_cast<double>(snap_.total_phys_bytes)) *
                    static_cast<double>(bar_w)
                );
                const float max_w = std::max(0.0f, bar_rc.right - bx);
                const float sw = std::clamp(seg_w, 0.0f, max_w);
                if (sw <= 0.25f) {
                    return;
                }
                ComPtr<ID2D1SolidColorBrush> sb;
                if (SUCCEEDED(rt->CreateSolidColorBrush(col, &sb))) {
                    rt->FillRectangle(D2D1::RectF(bx, bar_rc.top, bx + sw, bar_rc.bottom), sb.Get());
                }
                bx += sw;
            };
            draw_seg(snap_.active_bytes, col_active);
            draw_seg(snap_.modified_bytes, col_modified);
            draw_seg(snap_.standby_bytes, col_standby);
            rt->PopLayer();
        }
    }

    // 2x2 Full-text kernel legend (zero abbreviations).
    const float leg_x0 = hero.left + rf(sx(18));
    const float leg_mid = (hero.left + hero.right) * 0.5f + rf(sx(6));
    const float leg_y0 = hero.top + rf(sx(123));
    const float leg_y1 = hero.top + rf(sx(142));
    const float dot_r = rf(sx(4));

    const auto draw_legend = [&](float lx, float ly, float rx, D2D1_COLOR_F dot, const std::wstring& txt) {
        ComPtr<ID2D1SolidColorBrush> db;
        if (SUCCEEDED(rt->CreateSolidColorBrush(dot, &db))) {
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(lx + dot_r, ly + rf(sx(8))), dot_r, dot_r), db.Get());
        }
        draw_dwrite_text(
            rt,
            dwrite_factory_.Get(),
            ui_font_family_,
            txt,
            pt_px(8.5f),
            DWRITE_FONT_WEIGHT_NORMAL,
            D2D1::RectF(lx + dot_r * 2.0f + rf(sx(7)), ly, rx, ly + rf(sx(16))),
            col_sub,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );
    };

    draw_legend(leg_x0, leg_y0, leg_mid - rf(sx(8)), col_active,
                L"Active Memory: " + MemoryEngine::format_bytes(snap_.active_bytes));
    draw_legend(leg_mid, leg_y0, hero.right - rf(sx(16)), col_standby,
                L"Standby Memory: " + MemoryEngine::format_bytes(snap_.standby_bytes));
    draw_legend(leg_x0, leg_y1, leg_mid - rf(sx(8)), col_modified,
                L"Modified Memory: " + MemoryEngine::format_bytes(snap_.modified_bytes));
    draw_legend(leg_mid, leg_y1, hero.right - rf(sx(16)), col_free_dot,
                L"Free and Zeroed: " + MemoryEngine::format_bytes(snap_.free_zero_bytes));

    // Deep Clean Targets card.
    const D2D1_RECT_F deep_card = D2D1::RectF(rf(pad), rf(sx(294)), rf(w - pad), rf(sx(406)));
    fill_rounded_box(rt, deep_card, card_r, col_card, col_card_border);
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        L"DEEP CLEAN TARGETS",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(deep_card.left + rf(sx(16)), deep_card.top + rf(sx(10)), deep_card.right - rf(sx(16)), deep_card.top + rf(sx(26))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Smart Auto-Clean card.
    const D2D1_RECT_F auto_card = D2D1::RectF(rf(pad), rf(sx(416)), rf(w - pad), rf(sx(512)));
    fill_rounded_box(rt, auto_card, card_r, col_card, col_card_border);

    const std::wstring thresh_str = std::format(
        L"Triggers at {}% Memory or {} MB Standby  •  {} seconds cooldown",
        config_.auto_ram_percent_threshold,
        config_.auto_standby_mb_threshold,
        config_.auto_cooldown_seconds
    );
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        thresh_str,
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(auto_card.left + rf(sx(16)), rf(sx(454)), auto_card.right - rf(sx(16)), rf(sx(472))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        L"Automatic Updates",
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(auto_card.left + rf(sx(16)), rf(sx(478)), auto_card.left + rf(sx(176)), rf(sx(504))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Bottom status bar.
    const float foot_y = rf(sx(520));
    const float foot_h = rf(sx(20));
    const float sdot_r = rf(sx(7)) * 0.5f;
    ComPtr<ID2D1SolidColorBrush> sdot_brush;
    if (SUCCEEDED(rt->CreateSolidColorBrush(status_is_alert_ ? col_warn : col_ok, &sdot_brush))) {
        rt->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(rf(pad) + sdot_r + 1.0f, foot_y + foot_h * 0.5f), sdot_r, sdot_r),
            sdot_brush.Get()
        );
    }
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        status_line_,
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(rf(pad + sx(14)), foot_y, rf(w - pad), foot_y + foot_h),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
}

void MainWindow::paint_about(ID2D1RenderTarget* rt, int w, int h) {
    (void)h;
    const auto pt_px = [&](float pt) -> float {
        return pt * static_cast<float>(dpi_) / 72.0f;
    };

    const int pad = sx(20);
    const float card_r = rf(sx(12));
    const D2D1_COLOR_F col_card = rgba(26, 30, 40, mica_enabled_ ? 0.88f : 0.97f);
    const D2D1_COLOR_F col_card_border = rgba(255, 255, 255, 0.14f);
    const D2D1_COLOR_F col_text = rgba(246, 249, 254, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(206, 216, 232, 1.0f);
    const D2D1_COLOR_F col_accent = rgba(96, 178, 255, 1.0f);

    // Card 1: App identity & creators.
    const D2D1_RECT_F id_card = D2D1::RectF(rf(pad), rf(sx(68)), rf(w - pad), rf(sx(162)));
    fill_rounded_box(rt, id_card, card_r, col_card, col_card_border);

    const float big_logo = rf(sx(60));
    draw_rambai_logo(rt, id_card.left + rf(sx(18)), id_card.top + rf(sx(17)), big_logo, true);

    const float tx = id_card.left + rf(sx(94));
    const float tr = id_card.right - rf(sx(16));
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        L"RamBai — Native Windows Memory Cleaner",
        pt_px(12.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(tx, id_card.top + rf(sx(14)), tr, id_card.top + rf(sx(36))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        std::format(L"Version {}  •  64-Bit Windows 10 and Windows 11", kAppVersionW),
        pt_px(9.0f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(tx, id_card.top + rf(sx(38)), tr, id_card.top + rf(sx(56))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        L"Created by leebayouk and Gemini",
        pt_px(9.5f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(tx, id_card.top + rf(sx(60)), tr, id_card.top + rf(sx(80))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Card 2: How this application runs.
    const D2D1_RECT_F how_card = D2D1::RectF(rf(pad), rf(sx(174)), rf(w - pad), rf(sx(352)));
    fill_rounded_box(rt, how_card, card_r, col_card, col_card_border);

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        L"HOW THIS APPLICATION RUNS",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(how_card.left + rf(sx(16)), how_card.top + rf(sx(10)), how_card.right - rf(sx(16)), how_card.top + rf(sx(26))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring how_body =
        L"\u2022 Live Kernel Telemetry: Reads Windows memory page lists and system file cache directly from ntdll.dll every second.\n"
        L"\u2022 Safe Clean: Purges the Standby Page List and combines duplicate physical memory pages without evicting active application working sets.\n"
        L"\u2022 Deep Clean: Empties working sets, flushes modified pages, trims system file and registry caches, and clears standby memory.\n"
        L"\u2022 Smart Auto-Clean: Monitors memory pressure automatically and pauses while fullscreen games or applications are running.";

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        how_body,
        pt_px(8.8f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(how_card.left + rf(sx(16)), how_card.top + rf(sx(30)), how_card.right - rf(sx(16)), how_card.bottom - rf(sx(10))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );

    // Card 3: What it was made of.
    const D2D1_RECT_F tech_card = D2D1::RectF(rf(pad), rf(sx(364)), rf(w - pad), rf(sx(478)));
    fill_rounded_box(rt, tech_card, card_r, col_card, col_card_border);

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        L"WHAT IT WAS MADE OF",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(tech_card.left + rf(sx(16)), tech_card.top + rf(sx(10)), tech_card.right - rf(sx(16)), tech_card.top + rf(sx(26))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring tech_body =
        L"\u2022 Core: Native C++20 and Win32 Application Programming Interface with zero external user interface frameworks.\n"
        L"\u2022 Graphics: Direct2D vector rendering, DirectWrite typography, and native Windows 11 Dark Mica backdrop.\n"
        L"\u2022 System and Updates: Windows NT Kernel Memory APIs, WinHTTP, and SHA-256 verification via Windows Cryptography.";

    draw_dwrite_text(
        rt,
        dwrite_factory_.Get(),
        ui_font_family_,
        tech_body,
        pt_px(8.8f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(tech_card.left + rf(sx(16)), tech_card.top + rf(sx(30)), tech_card.right - rf(sx(16)), tech_card.bottom - rf(sx(10))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );
}

LRESULT CALLBACK MainWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lparam);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->handle_message(msg, wparam, lparam);
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT MainWindow::handle_message(UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == msg_taskbar_created_ && msg_taskbar_created_ != 0) {
        tray_.create(hwnd_, d2d_factory_.Get(), dwrite_factory_.Get(), snap_.memory_load_percent, kAppName);
        return 0;
    }

    switch (msg) {
        case WM_NCCALCSIZE:
            if (wparam == TRUE) {
                return 0;
            }
            break;

        case WM_CREATE: {
            {
                std::lock_guard<std::mutex> lock(update_bridge_->mu);
                update_bridge_->hwnd = hwnd_;
            }
            msg_taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
            apply_dark_mica_chrome();
            snap_ = engine_.query_snapshot();
            tray_.create(hwnd_, d2d_factory_.Get(), dwrite_factory_.Get(), snap_.memory_load_percent, kAppName);
            RegisterHotKey(hwnd_, kHotkeyId, config_.hotkey_modifiers, config_.hotkey_vk);
            SetTimer(hwnd_, kTimerRefreshId, 1000, nullptr);
            if (config_.auto_check_updates) {
                start_update_check(true);
            }
            return 0;
        }

        case WM_TIMER:
            if (wparam == kTimerRefreshId) {
                refresh_telemetry();
            }
            return 0;

        case WM_HOTKEY:
            if (wparam == kHotkeyId) {
                execute_clean(MemoryEngine::safe_preset(), L"Shortcut Safe Clean");
            }
            return 0;

        case WM_KEYDOWN:
            if (wparam == VK_ESCAPE) {
                if (show_about_) {
                    show_about_ = false;
                    hovered_id_ = ControlId::None;
                    rebuild_layout();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                } else {
                    ShowWindow(hwnd_, SW_HIDE);
                    trim_self_working_set();
                }
                return 0;
            }
            break;

        case WM_SETCURSOR:
            if (LOWORD(lparam) == HTCLIENT && hovered_id_ != ControlId::None) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd_, &ps);
            paint(hdc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            if (!mouse_tracked_) {
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd_, 0};
                TrackMouseEvent(&tme);
                mouse_tracked_ = true;
            }
            const POINT pt{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            const ControlId hit = hit_test(pt);
            if (hit != hovered_id_) {
                hovered_id_ = hit;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            mouse_tracked_ = false;
            pressed_id_ = ControlId::None;
            if (hovered_id_ != ControlId::None) {
                hovered_id_ = ControlId::None;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            const POINT pt{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            const ControlId hit = hit_test(pt);
            if (hit == ControlId::None) {
                ReleaseCapture();
                SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            } else {
                pressed_id_ = hit;
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            const POINT pt{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            const ControlId hit = hit_test(pt);
            const ControlId pressed = pressed_id_;
            pressed_id_ = ControlId::None;
            if (hit != ControlId::None && hit == pressed) {
                handle_click(hit);
            }
            return 0;
        }

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wparam);
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            SetWindowPos(
                hwnd_,
                nullptr,
                suggested->left,
                suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE
            );
            rebuild_layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case kMsgUpdateCheckDone: {
            std::unique_ptr<UpdateInfo> info(reinterpret_cast<UpdateInfo*>(lparam));
            update_busy_ = false;
            if (info && info->success) {
                status_is_alert_ = false;
                if (info->update_available) {
                    pending_update_ = *info;
                    status_line_ = std::format(L"Update {} is available. Click Install to upgrade.", info->latest_tag);
                } else if (!update_silent_check_) {
                    status_line_ = std::format(L"RamBai Version {} is up to date.", kAppVersionW);
                }
            } else if (!update_silent_check_) {
                status_is_alert_ = true;
                status_line_ = L"Update check failed: " + (info ? info->error : L"Unknown error");
            }
            rebuild_layout();
            if (IsWindowVisible(hwnd_)) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case kMsgUpdateInstallDone: {
            std::unique_ptr<UpdateInstallResult> res(reinterpret_cast<UpdateInstallResult*>(lparam));
            update_busy_ = false;
            if (res && res->success) {
                DestroyWindow(hwnd_);
                return 0;
            }
            status_is_alert_ = true;
            status_line_ = res ? res->message : L"Update failed";
            rebuild_layout();
            if (IsWindowVisible(hwnd_)) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case kMsgTrayIcon:
            if (lparam == WM_LBUTTONDBLCLK || lparam == WM_LBUTTONUP) {
                if (IsWindowVisible(hwnd_)) {
                    ShowWindow(hwnd_, SW_HIDE);
                    trim_self_working_set();
                } else {
                    ShowWindow(hwnd_, SW_SHOW);
                    SetForegroundWindow(hwnd_);
                    refresh_telemetry();
                }
            } else if (lparam == WM_RBUTTONUP) {
                const std::wstring upd_text = pending_update_.update_available
                    ? (L"Install Update " + pending_update_.latest_tag)
                    : L"Check for Updates";
                tray_.show_context_menu(
                    hwnd_,
                    IsWindowVisible(hwnd_) != FALSE,
                    config_.auto_clean_enabled,
                    upd_text
                );
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wparam)) {
                case kCmdShowHide:
                    if (IsWindowVisible(hwnd_)) {
                        ShowWindow(hwnd_, SW_HIDE);
                        trim_self_working_set();
                    } else {
                        ShowWindow(hwnd_, SW_SHOW);
                        SetForegroundWindow(hwnd_);
                        refresh_telemetry();
                    }
                    break;
                case kCmdSafeClean:
                    execute_clean(MemoryEngine::safe_preset(), L"System Tray Safe Clean");
                    break;
                case kCmdDeepClean:
                    execute_clean(config_.deep_clean, L"System Tray Deep Clean");
                    break;
                case kCmdToggleAuto:
                    handle_click(ControlId::ChkAutoClean);
                    break;
                case kCmdCheckUpdate:
                    handle_click(ControlId::BtnUpdate);
                    break;
                case kCmdOpenIni:
                    handle_click(ControlId::BtnOpenIni);
                    break;
                case kCmdExit:
                    DestroyWindow(hwnd_);
                    break;
            }
            return 0;

        case WM_CLOSE:
            ShowWindow(hwnd_, SW_HIDE);
            trim_self_working_set();
            return 0;

        case WM_DESTROY: {
            {
                std::lock_guard<std::mutex> lock(update_bridge_->mu);
                update_bridge_->hwnd = nullptr;
            }
            KillTimer(hwnd_, kTimerRefreshId);
            UnregisterHotKey(hwnd_, kHotkeyId);
            tray_.destroy();
            dc_rt_.Reset();
            PostQuitMessage(0);
            return 0;
        }
    }

    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

}  // namespace rambai
