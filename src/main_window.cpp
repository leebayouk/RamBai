#include "main_window.hpp"

#include "resource.hpp"
#include "version.hpp"

#include <dwmapi.h>
#include <objidl.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cstring>
#include <format>
#include <memory>
#include <thread>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus

#include <gdiplus.h>

namespace rambai {

namespace {

constexpr wchar_t kWindowClassName[] = L"RamBaiMainWindowClass";
constexpr UINT_PTR kTimerRefreshId = 1;
constexpr int kHotkeyId = 1;

constexpr UINT kMsgUpdateCheckDone = WM_APP + 10;
constexpr UINT kMsgUpdateInstallDone = WM_APP + 11;

constexpr int kLogicalWidth = 480;
constexpr int kLogicalHeight = 468;

// Windows 11 DWM attribute IDs.
constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmSystemBackdropType = 38;
constexpr DWORD kDwmCornerRound = 2;
constexpr DWORD kDwmBackdropMica = 2;
constexpr DWORD kDwmBackdropMicaAlt = 4;

Gdiplus::REAL rf(int v) noexcept {
    return static_cast<Gdiplus::REAL>(v);
}

Gdiplus::RectF to_rectf(const RECT& r) noexcept {
    return Gdiplus::RectF(
        static_cast<Gdiplus::REAL>(r.left),
        static_cast<Gdiplus::REAL>(r.top),
        static_cast<Gdiplus::REAL>(r.right - r.left),
        static_cast<Gdiplus::REAL>(r.bottom - r.top)
    );
}

void add_rounded_rect(Gdiplus::GraphicsPath& path, Gdiplus::RectF r, Gdiplus::REAL radius) {
    const Gdiplus::REAL max_r = std::min(r.Width, r.Height) * 0.5f;
    const Gdiplus::REAL cr = std::clamp(radius, 0.0f, max_r);
    if (cr <= 0.1f) {
        path.AddRectangle(r);
        return;
    }
    const Gdiplus::REAL d = cr * 2.0f;
    path.AddArc(r.X, r.Y, d, d, 180.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y, d, d, 270.0f, 90.0f);
    path.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0.0f, 90.0f);
    path.AddArc(r.X, r.Y + r.Height - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void fill_rounded_rect(
    Gdiplus::Graphics& g,
    Gdiplus::RectF r,
    Gdiplus::REAL radius,
    const Gdiplus::Brush& brush
) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, r, radius);
    g.FillPath(&brush, &path);
}

void draw_rounded_card(
    Gdiplus::Graphics& g,
    Gdiplus::RectF r,
    Gdiplus::REAL radius,
    Gdiplus::Color fill,
    Gdiplus::Color border
) {
    Gdiplus::GraphicsPath path;
    add_rounded_rect(path, r, radius);
    Gdiplus::SolidBrush fill_brush(fill);
    Gdiplus::Pen border_pen(border, 1.0f);
    g.FillPath(&fill_brush, &path);
    g.DrawPath(&border_pen, &path);
}

void draw_rambai_logo(Gdiplus::Graphics& g, Gdiplus::REAL x, Gdiplus::REAL y, Gdiplus::REAL s) {
    const Gdiplus::REAL pad = s * 0.04f;
    const Gdiplus::REAL w = s - pad * 2.0f;
    const Gdiplus::RectF outer(x + pad, y + pad, w, w);

    Gdiplus::GraphicsPath bg_path;
    add_rounded_rect(bg_path, outer, s * 0.24f);

    Gdiplus::LinearGradientBrush bg_brush(
        Gdiplus::PointF(x, y),
        Gdiplus::PointF(x + s, y + s),
        Gdiplus::Color(255, 24, 30, 44),
        Gdiplus::Color(255, 13, 17, 26)
    );
    g.FillPath(&bg_brush, &bg_path);

    Gdiplus::Pen border_pen(Gdiplus::Color(255, 66, 168, 255), std::max(1.0f, s * 0.06f));
    g.DrawPath(&border_pen, &bg_path);

    const Gdiplus::REAL chip_x = x + s * 0.20f;
    const Gdiplus::REAL chip_y = y + s * 0.30f;
    const Gdiplus::REAL chip_w = s * 0.60f;
    const Gdiplus::REAL chip_h = s * 0.36f;
    Gdiplus::SolidBrush chip_brush(Gdiplus::Color(255, 62, 146, 255));
    fill_rounded_rect(g, Gdiplus::RectF(chip_x, chip_y, chip_w, chip_h), s * 0.05f, chip_brush);

    Gdiplus::SolidBrush die_brush(Gdiplus::Color(255, 17, 21, 30));
    const Gdiplus::REAL die_w = chip_w * 0.22f;
    const Gdiplus::REAL die_h = chip_h * 0.56f;
    const Gdiplus::REAL die_y = chip_y + (chip_h - die_h) * 0.5f;
    for (int i = 0; i < 3; ++i) {
        const Gdiplus::REAL die_x = chip_x + chip_w * (0.09f + static_cast<Gdiplus::REAL>(i) * 0.30f);
        fill_rounded_rect(g, Gdiplus::RectF(die_x, die_y, die_w, die_h), s * 0.025f, die_brush);
    }

    Gdiplus::SolidBrush pin_brush(Gdiplus::Color(255, 56, 214, 196));
    const Gdiplus::REAL pin_w = std::max(1.2f, s * 0.065f);
    const Gdiplus::REAL pin_h = std::max(2.0f, s * 0.11f);
    const Gdiplus::REAL pin_y = chip_y + chip_h + s * 0.045f;
    for (int i = 0; i < 5; ++i) {
        const Gdiplus::REAL pin_x = chip_x + chip_w * (0.06f + static_cast<Gdiplus::REAL>(i) * 0.205f);
        g.FillRectangle(&pin_brush, pin_x, pin_y, pin_w, pin_h);
    }
}

void draw_text(
    Gdiplus::Graphics& g,
    const std::wstring& text,
    const Gdiplus::Font& font,
    Gdiplus::RectF rect,
    Gdiplus::Color color,
    Gdiplus::StringAlignment h_align,
    Gdiplus::StringAlignment v_align = Gdiplus::StringAlignmentCenter,
    bool ellipsis = false
) {
    std::unique_ptr<Gdiplus::StringFormat> fmt(Gdiplus::StringFormat::GenericTypographic()->Clone());
    fmt->SetAlignment(h_align);
    fmt->SetLineAlignment(v_align);
    fmt->SetFormatFlags(fmt->GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap);
    if (ellipsis) {
        fmt->SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
    }
    Gdiplus::SolidBrush brush(color);
    g.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, rect, fmt.get(), &brush);
}

}  // namespace

MainWindow::MainWindow(MemoryEngine& engine, AppConfig& config, std::wstring ini_path)
    : engine_(engine),
      config_(config),
      ini_path_(std::move(ini_path)),
      status_line_(std::format(L"Ready  |  Hotkey: Ctrl+Alt+R")) {}

int MainWindow::sx(int logical_px) const noexcept {
    return MulDiv(logical_px, static_cast<int>(dpi_), 96);
}

bool MainWindow::create(HINSTANCE instance, bool start_minimized) {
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

    // Standard top-level style paired with WM_NCCALCSIZE=0 removes the OS header
    // while enabling native Windows 11 Dark Mica, rounded corners, and drop shadow.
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
    SetWindowPos(
        hwnd_,
        nullptr,
        cx,
        cy,
        scaled_w,
        scaled_h,
        SWP_NOZORDER | SWP_FRAMECHANGED
    );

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

    const COLORREF border = RGB(58, 66, 82);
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
    const int pad = sx(18);
    const int full_w = w - pad * 2;
    const int gap = sx(10);
    const int half_w = (full_w - gap) / 2;

    // Compact frameless window controls (top-right).
    const int ctrl_y = sx(14);
    const int ctrl_h = sx(24);
    const int ctrl_w = sx(28);
    items_.push_back({
        ControlId::BtnMinimize,
        {w - pad - ctrl_w * 2 - sx(6), ctrl_y, w - pad - ctrl_w - sx(6), ctrl_y + ctrl_h},
        L"-",
        ItemKind::WindowControl,
        false,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnClose,
        {w - pad - ctrl_w, ctrl_y, w - pad, ctrl_y + ctrl_h},
        L"x",
        ItemKind::WindowControl,
        false,
        true,
        false
    });

    // Primary clean action buttons.
    const int btn_y = sx(196);
    const int btn_h = sx(38);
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
        L"Deep Clean (Selected)",
        ItemKind::Button,
        false,
        false,
        false
    });

    // Deep Clean targets inside card (2x3 grid).
    const int card_in_x = pad + sx(14);
    const int card_in_w = full_w - sx(28);
    const int col_gap = sx(12);
    const int col_w = (card_in_w - col_gap) / 2;
    const int chk_y0 = sx(268);
    const int chk_h = sx(24);
    const int chk_step = sx(25);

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
    const int tog_y = sx(366);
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
    const int util_y = sx(398);
    const int util_h = sx(24);
    const int ini_w = sx(66);
    const int upd_w = sx(104);

    std::wstring upd_label = L"Check Update";
    bool upd_primary = false;
    if (update_busy_) {
        upd_label = L"Updating...";
    } else if (pending_update_.update_available) {
        upd_label = L"Install " + pending_update_.latest_tag;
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
        L"Edit INI",
        ItemKind::Button,
        false,
        false,
        false
    });
}

void MainWindow::refresh_telemetry() {
    snap_ = engine_.query_snapshot();

    const std::wstring tip = std::format(
        L"{} | RAM {}% | Standby {} | Free {}",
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
        execute_clean(opts, hit_standby_bug ? L"Auto-Standby" : L"Auto-RAM");
    }
}

void MainWindow::execute_clean(const CleanOptions& opts, const wchar_t* tag) {
    const CleanReport rep = engine_.run_clean(opts);
    snap_ = engine_.query_snapshot();
    status_is_alert_ = (rep.steps_failed > 0);

    if (rep.steps_failed == 0) {
        status_line_ = std::format(
            L"{}: Avail {} | Standby {} ({} ms)",
            tag,
            MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
            MemoryEngine::format_signed_mb(rep.standby_delta_bytes),
            rep.elapsed_ms
        );
    } else {
        status_line_ = std::format(
            L"{}: Avail {} ({} ok, {} failed, {} ms)",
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
        status_line_ = L"Checking GitHub for updates...";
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
    status_line_ = L"Downloading " + pending_update_.latest_tag + L"...";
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

    HGDIOBJ old_bmp = SelectObject(mem_dc.get(), back_buf.get());
    std::memset(bits, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);

    {
        Gdiplus::Bitmap canvas(w, h, w * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Gdiplus::Graphics g(&canvas);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

        // Dark Mica backdrop (Windows 11 transparent pass-through) or dark Mica-tinted fallback (Windows 10).
        if (!mica_enabled_) {
            Gdiplus::LinearGradientBrush bg_grad(
                Gdiplus::PointF(0.0f, 0.0f),
                Gdiplus::PointF(rf(w), rf(h)),
                Gdiplus::Color(255, 22, 25, 33),
                Gdiplus::Color(255, 14, 16, 22)
            );
            g.FillRectangle(&bg_grad, 0.0f, 0.0f, rf(w), rf(h));

            Gdiplus::Pen outer_pen(Gdiplus::Color(255, 52, 58, 72), 1.0f);
            g.DrawRectangle(&outer_pen, 0.5f, 0.5f, rf(w) - 1.0f, rf(h) - 1.0f);
        } else {
            // Very light dark veil over Windows 11 Mica to keep foreground contrast crisp on bright wallpapers.
            Gdiplus::SolidBrush veil(Gdiplus::Color(36, 12, 14, 20));
            g.FillRectangle(&veil, 0.0f, 0.0f, rf(w), rf(h));
        }

        // Translucent Mica-layered palette.
        const BYTE card_a = mica_enabled_ ? 168 : 235;
        const Gdiplus::Color col_card(card_a, 28, 32, 42);
        const Gdiplus::Color col_card_border(mica_enabled_ ? 34 : 52, 255, 255, 255);
        const Gdiplus::Color col_text(255, 240, 244, 250);
        const Gdiplus::Color col_muted(255, 154, 166, 186);
        const Gdiplus::Color col_accent(255, 64, 150, 255);
        const Gdiplus::Color col_accent_hover(255, 92, 168, 255);
        const Gdiplus::Color col_btn(mica_enabled_ ? 175 : 240, 42, 48, 60);
        const Gdiplus::Color col_btn_hover(mica_enabled_ ? 210 : 255, 56, 64, 80);
        const Gdiplus::Color col_danger(230, 208, 56, 62);
        const Gdiplus::Color col_active(255, 68, 152, 255);
        const Gdiplus::Color col_modified(255, 236, 174, 62);
        const Gdiplus::Color col_standby(255, 52, 198, 184);
        const Gdiplus::Color col_track(mica_enabled_ ? 130 : 210, 18, 22, 30);
        const Gdiplus::Color col_ok(255, 62, 204, 134);
        const Gdiplus::Color col_warn(255, 236, 174, 62);

        Gdiplus::FontFamily family(L"Segoe UI");
        const auto pt_to_px = [&](Gdiplus::REAL pt) -> Gdiplus::REAL {
            return pt * static_cast<Gdiplus::REAL>(dpi_) / 72.0f;
        };

        Gdiplus::Font font_brand(&family, pt_to_px(10.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font font_gauge(&family, pt_to_px(15.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font font_metric(&family, pt_to_px(10.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font font_body(&family, pt_to_px(9.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font font_btn(&family, pt_to_px(9.0f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font font_small(&family, pt_to_px(8.0f), Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font font_badge(&family, pt_to_px(7.5f), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        const int pad = sx(18);
        const Gdiplus::REAL card_r = rf(sx(12));

        // Top integrated brand bar (logo + name + version + privilege pill).
        const Gdiplus::REAL logo_sz = rf(sx(24));
        draw_rambai_logo(g, rf(pad), rf(sx(14)), logo_sz);

        draw_text(
            g,
            kAppName,
            font_brand,
            Gdiplus::RectF(rf(pad + sx(32)), rf(sx(14)), rf(sx(76)), logo_sz),
            col_text,
            Gdiplus::StringAlignmentNear
        );

        const Gdiplus::RectF ver_rc(rf(pad + sx(98)), rf(sx(17)), rf(sx(48)), rf(sx(18)));
        draw_rounded_card(g, ver_rc, rf(sx(6)), Gdiplus::Color(110, 44, 52, 68), col_card_border);
        draw_text(
            g,
            std::format(L"v{}", kAppVersionW),
            font_badge,
            ver_rc,
            col_muted,
            Gdiplus::StringAlignmentCenter
        );

        const bool ready = engine_.is_elevated() && engine_.has_profile_priv();
        const Gdiplus::Color badge_col = ready ? col_ok : col_warn;
        const Gdiplus::RectF priv_rc(rf(pad + sx(152)), rf(sx(17)), rf(sx(56)), rf(sx(18)));
        draw_rounded_card(
            g,
            priv_rc,
            rf(sx(6)),
            Gdiplus::Color(36, badge_col.GetR(), badge_col.GetG(), badge_col.GetB()),
            Gdiplus::Color(150, badge_col.GetR(), badge_col.GetG(), badge_col.GetB())
        );
        draw_text(
            g,
            ready ? L"ADMIN" : L"LIMITED",
            font_badge,
            priv_rc,
            badge_col,
            Gdiplus::StringAlignmentCenter
        );

        // Hero telemetry card.
        const Gdiplus::RectF hero_card(rf(pad), rf(sx(48)), rf(w - pad * 2), rf(sx(138)));
        draw_rounded_card(g, hero_card, card_r, col_card, col_card_border);

        // Circular RAM load ring gauge (left of hero card).
        const Gdiplus::REAL ring_sz = rf(sx(74));
        const Gdiplus::REAL ring_x = hero_card.X + rf(sx(16));
        const Gdiplus::REAL ring_y = hero_card.Y + rf(sx(12));
        const Gdiplus::REAL ring_w = rf(sx(7));

        Gdiplus::Color ring_col = col_accent;
        if (snap_.memory_load_percent >= 85) {
            ring_col = Gdiplus::Color(255, 228, 76, 80);
        } else if (snap_.memory_load_percent >= 70) {
            ring_col = col_warn;
        }

        Gdiplus::Pen track_pen(col_track, ring_w);
        g.DrawEllipse(&track_pen, ring_x, ring_y, ring_sz, ring_sz);

        const Gdiplus::REAL sweep =
            std::clamp(static_cast<Gdiplus::REAL>(snap_.memory_load_percent), 0.0f, 100.0f) * 3.6f;
        if (sweep > 0.5f) {
            Gdiplus::Pen arc_pen(ring_col, ring_w);
            arc_pen.SetStartCap(Gdiplus::LineCapRound);
            arc_pen.SetEndCap(Gdiplus::LineCapRound);
            g.DrawArc(&arc_pen, ring_x, ring_y, ring_sz, ring_sz, -90.0f, sweep);
        }

        draw_text(
            g,
            std::format(L"{}%", snap_.memory_load_percent),
            font_gauge,
            Gdiplus::RectF(ring_x, ring_y, ring_sz, ring_sz - rf(sx(6))),
            col_text,
            Gdiplus::StringAlignmentCenter
        );
        draw_text(
            g,
            L"RAM",
            font_badge,
            Gdiplus::RectF(ring_x, ring_y + rf(sx(44)), ring_sz, rf(sx(14))),
            col_muted,
            Gdiplus::StringAlignmentCenter
        );

        // Physical memory headline & secondary stats (right of gauge).
        const Gdiplus::REAL info_x = ring_x + ring_sz + rf(sx(18));
        const Gdiplus::REAL info_w = (hero_card.X + hero_card.Width) - info_x - rf(sx(16));

        const uint64_t used_phys =
            (snap_.total_phys_bytes >= snap_.avail_phys_bytes)
                ? (snap_.total_phys_bytes - snap_.avail_phys_bytes)
                : 0;
        draw_text(
            g,
            std::format(
                L"{} / {} Used",
                MemoryEngine::format_bytes(used_phys),
                MemoryEngine::format_bytes(snap_.total_phys_bytes)
            ),
            font_metric,
            Gdiplus::RectF(info_x, hero_card.Y + rf(sx(14)), info_w, rf(sx(20))),
            col_text,
            Gdiplus::StringAlignmentNear,
            Gdiplus::StringAlignmentCenter,
            true
        );

        draw_text(
            g,
            std::format(L"Available: {}", MemoryEngine::format_bytes(snap_.avail_phys_bytes)),
            font_body,
            Gdiplus::RectF(info_x, hero_card.Y + rf(sx(36)), info_w, rf(sx(18))),
            col_muted,
            Gdiplus::StringAlignmentNear,
            Gdiplus::StringAlignmentCenter,
            true
        );

        const std::wstring cache_str = snap_.has_file_cache
            ? std::format(L"File Cache: {}", MemoryEngine::format_bytes(snap_.file_cache_bytes))
            : L"File Cache: N/A";
        draw_text(
            g,
            cache_str,
            font_body,
            Gdiplus::RectF(info_x, hero_card.Y + rf(sx(54)), info_w, rf(sx(18))),
            col_muted,
            Gdiplus::StringAlignmentNear,
            Gdiplus::StringAlignmentCenter,
            true
        );

        // Segmented kernel memory pill bar inside hero card.
        const Gdiplus::RectF bar_rc(
            hero_card.X + rf(sx(16)),
            hero_card.Y + rf(sx(96)),
            hero_card.Width - rf(sx(32)),
            rf(sx(10))
        );
        Gdiplus::GraphicsPath bar_clip;
        add_rounded_rect(bar_clip, bar_rc, bar_rc.Height * 0.5f);
        Gdiplus::SolidBrush bar_bg(col_track);
        g.FillPath(&bar_bg, &bar_clip);

        if (snap_.total_phys_bytes > 0) {
            const auto state = g.Save();
            g.SetClip(&bar_clip);
            Gdiplus::REAL bx = bar_rc.X;
            const auto draw_seg = [&](uint64_t bytes, Gdiplus::Color col) {
                const Gdiplus::REAL seg_w =
                    static_cast<Gdiplus::REAL>(
                        (static_cast<double>(bytes) / static_cast<double>(snap_.total_phys_bytes)) *
                        static_cast<double>(bar_rc.Width)
                    );
                const Gdiplus::REAL max_w = std::max(0.0f, (bar_rc.X + bar_rc.Width) - bx);
                const Gdiplus::REAL sw = std::clamp(seg_w, 0.0f, max_w);
                if (sw <= 0.25f) {
                    return;
                }
                Gdiplus::SolidBrush sb(col);
                g.FillRectangle(&sb, bx, bar_rc.Y, sw, bar_rc.Height);
                bx += sw;
            };
            draw_seg(snap_.active_bytes, col_active);
            draw_seg(snap_.modified_bytes, col_modified);
            draw_seg(snap_.standby_bytes, col_standby);
            g.Restore(state);
        }

        // Single-row compact 4-column kernel legend.
        const Gdiplus::REAL leg_y = hero_card.Y + rf(sx(113));
        const Gdiplus::REAL leg_w = (hero_card.Width - rf(sx(32))) / 4.0f;
        const auto draw_legend = [&](int idx, Gdiplus::Color dot, const std::wstring& txt) {
            const Gdiplus::REAL lx = hero_card.X + rf(sx(16)) + static_cast<Gdiplus::REAL>(idx) * leg_w;
            const Gdiplus::REAL dot_sz = rf(sx(7));
            Gdiplus::SolidBrush db(dot);
            g.FillEllipse(&db, lx, leg_y + rf(sx(4)), dot_sz, dot_sz);
            draw_text(
                g,
                txt,
                font_small,
                Gdiplus::RectF(lx + dot_sz + rf(sx(5)), leg_y, leg_w - dot_sz - rf(sx(6)), rf(sx(16))),
                col_muted,
                Gdiplus::StringAlignmentNear,
                Gdiplus::StringAlignmentCenter,
                true
            );
        };

        draw_legend(0, col_active, L"Act " + MemoryEngine::format_bytes(snap_.active_bytes));
        draw_legend(1, col_modified, L"Mod " + MemoryEngine::format_bytes(snap_.modified_bytes));
        draw_legend(2, col_standby, L"Stb " + MemoryEngine::format_bytes(snap_.standby_bytes));
        draw_legend(3, Gdiplus::Color(255, 86, 98, 118), L"Free " + MemoryEngine::format_bytes(snap_.free_zero_bytes));

        // Deep Clean Targets card.
        const Gdiplus::RectF deep_card(rf(pad), rf(sx(244)), rf(w - pad * 2), rf(sx(104)));
        draw_rounded_card(g, deep_card, card_r, col_card, col_card_border);
        draw_text(
            g,
            L"DEEP CLEAN TARGETS",
            font_badge,
            Gdiplus::RectF(deep_card.X + rf(sx(14)), deep_card.Y + rf(sx(8)), deep_card.Width - rf(sx(28)), rf(sx(14))),
            col_muted,
            Gdiplus::StringAlignmentNear
        );

        // Smart Auto-Clean card.
        const Gdiplus::RectF auto_card(rf(pad), rf(sx(356)), rf(w - pad * 2), rf(sx(74)));
        draw_rounded_card(g, auto_card, card_r, col_card, col_card_border);

        const std::wstring thresh_str = std::format(
            L"RAM >= {}%  |  Standby >= {} MB  |  {}s",
            config_.auto_ram_percent_threshold,
            config_.auto_standby_mb_threshold,
            config_.auto_cooldown_seconds
        );
        draw_text(
            g,
            thresh_str,
            font_small,
            Gdiplus::RectF(auto_card.X + rf(sx(14)), rf(sx(398)), auto_card.Width - rf(sx(206)), rf(sx(24))),
            col_muted,
            Gdiplus::StringAlignmentNear,
            Gdiplus::StringAlignmentCenter,
            true
        );

        // Interactive items (window controls, buttons, checkboxes, toggle switches).
        for (const auto& item : items_) {
            const bool hot = (item.id == hovered_id_);
            const Gdiplus::RectF r = to_rectf(item.rect);

            if (item.kind == ItemKind::WindowControl) {
                const Gdiplus::Color fill = hot
                    ? (item.is_danger_hover ? col_danger : col_btn_hover)
                    : Gdiplus::Color(0, 0, 0, 0);
                const Gdiplus::Color border = hot ? fill : Gdiplus::Color(0, 0, 0, 0);
                if (hot) {
                    draw_rounded_card(g, r, rf(sx(6)), fill, border);
                }
                const Gdiplus::Color icon_col = hot ? Gdiplus::Color(255, 255, 255, 255) : col_muted;
                Gdiplus::Pen p(icon_col, 1.4f);
                const Gdiplus::REAL cx = r.X + r.Width * 0.5f;
                const Gdiplus::REAL cy = r.Y + r.Height * 0.5f;
                const Gdiplus::REAL d = rf(sx(4));
                if (item.id == ControlId::BtnMinimize) {
                    g.DrawLine(&p, cx - d, cy, cx + d, cy);
                } else {
                    g.DrawLine(&p, cx - d, cy - d, cx + d, cy + d);
                    g.DrawLine(&p, cx + d, cy - d, cx - d, cy + d);
                }
            } else if (item.kind == ItemKind::Button) {
                const bool compact = (item.id == ControlId::BtnUpdate || item.id == ControlId::BtnOpenIni);
                const Gdiplus::Color fill = item.is_primary
                    ? (hot ? col_accent_hover : col_accent)
                    : (hot ? col_btn_hover : col_btn);
                const Gdiplus::Color border = item.is_primary
                    ? Gdiplus::Color(90, 255, 255, 255)
                    : col_card_border;
                draw_rounded_card(g, r, rf(sx(compact ? 6 : 9)), fill, border);
                draw_text(
                    g,
                    item.label,
                    compact ? font_small : font_btn,
                    r,
                    col_text,
                    Gdiplus::StringAlignmentCenter
                );
            } else if (item.kind == ItemKind::Checkbox) {
                const Gdiplus::REAL box = rf(sx(15));
                const Gdiplus::REAL by = r.Y + (r.Height - box) * 0.5f;
                const Gdiplus::RectF br(r.X, by, box, box);
                draw_rounded_card(
                    g,
                    br,
                    rf(sx(4)),
                    item.checked ? col_accent : Gdiplus::Color(120, 18, 22, 30),
                    (hot || item.checked) ? col_accent : Gdiplus::Color(90, 255, 255, 255)
                );
                if (item.checked) {
                    Gdiplus::Pen cp(Gdiplus::Color(255, 255, 255, 255), std::max(1.6f, rf(sx(2)) * 0.85f));
                    cp.SetStartCap(Gdiplus::LineCapRound);
                    cp.SetEndCap(Gdiplus::LineCapRound);
                    cp.SetLineJoin(Gdiplus::LineJoinRound);
                    const Gdiplus::PointF pts[3] = {
                        {br.X + box * 0.22f, br.Y + box * 0.52f},
                        {br.X + box * 0.43f, br.Y + box * 0.74f},
                        {br.X + box * 0.80f, br.Y + box * 0.28f}
                    };
                    g.DrawLines(&cp, pts, 3);
                }
                draw_text(
                    g,
                    item.label,
                    font_body,
                    Gdiplus::RectF(br.X + box + rf(sx(9)), r.Y, r.Width - box - rf(sx(9)), r.Height),
                    hot ? col_text : Gdiplus::Color(255, 218, 225, 236),
                    Gdiplus::StringAlignmentNear
                );
            } else if (item.kind == ItemKind::Toggle) {
                const Gdiplus::REAL tw = rf(sx(30));
                const Gdiplus::REAL th = rf(sx(16));
                const Gdiplus::REAL ty = r.Y + (r.Height - th) * 0.5f;
                const Gdiplus::RectF tr(r.X, ty, tw, th);
                draw_rounded_card(
                    g,
                    tr,
                    th * 0.5f,
                    item.checked ? col_accent : Gdiplus::Color(150, 42, 48, 60),
                    (hot || item.checked) ? col_accent : Gdiplus::Color(70, 255, 255, 255)
                );
                const Gdiplus::REAL knob = th - rf(sx(4));
                const Gdiplus::REAL kx = item.checked ? (tr.X + tw - knob - rf(sx(2))) : (tr.X + rf(sx(2)));
                Gdiplus::SolidBrush kb(Gdiplus::Color(255, 245, 248, 252));
                g.FillEllipse(&kb, kx, tr.Y + rf(sx(2)), knob, knob);

                draw_text(
                    g,
                    item.label,
                    font_body,
                    Gdiplus::RectF(tr.X + tw + rf(sx(9)), r.Y, r.Width - tw - rf(sx(9)), r.Height),
                    hot ? col_text : Gdiplus::Color(255, 222, 228, 238),
                    Gdiplus::StringAlignmentNear
                );
            }
        }

        // Bottom status bar pill.
        const Gdiplus::RectF foot(rf(pad), rf(sx(438)), rf(w - pad * 2), rf(sx(20)));
        const Gdiplus::REAL sdot = rf(sx(6));
        Gdiplus::SolidBrush sdot_brush(status_is_alert_ ? col_warn : col_ok);
        g.FillEllipse(&sdot_brush, foot.X + rf(sx(2)), foot.Y + (foot.Height - sdot) * 0.5f, sdot, sdot);
        draw_text(
            g,
            status_line_,
            font_small,
            Gdiplus::RectF(foot.X + rf(sx(14)), foot.Y, foot.Width - rf(sx(14)), foot.Height),
            col_muted,
            Gdiplus::StringAlignmentNear,
            Gdiplus::StringAlignmentCenter,
            true
        );
    }

    BitBlt(hdc, 0, 0, w, h, mem_dc.get(), 0, 0, SRCCOPY);
    SelectObject(mem_dc.get(), old_bmp);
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
        tray_.create(hwnd_, snap_.memory_load_percent, kAppName);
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
            tray_.create(hwnd_, snap_.memory_load_percent, kAppName);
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
                execute_clean(MemoryEngine::safe_preset(), L"Hotkey Safe");
            }
            return 0;

        case WM_KEYDOWN:
            if (wparam == VK_ESCAPE) {
                ShowWindow(hwnd_, SW_HIDE);
                trim_self_working_set();
                return 0;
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
                    status_line_ = std::format(L"Update {} available. Click Install", info->latest_tag);
                } else if (!update_silent_check_) {
                    status_line_ = std::format(L"Up to date ({} v{})", kAppName, kAppVersionW);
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
                    execute_clean(MemoryEngine::safe_preset(), L"Tray Safe");
                    break;
                case kCmdDeepClean:
                    execute_clean(config_.deep_clean, L"Tray Deep");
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
            PostQuitMessage(0);
            return 0;
        }
    }

    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

}  // namespace rambai
