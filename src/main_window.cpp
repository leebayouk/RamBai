#include "main_window.hpp"

#include "resource.hpp"
#include "version.hpp"

#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <format>
#include <thread>

namespace rambai {

namespace {

constexpr wchar_t kWindowClassName[] = L"RamBaiMainWindowClass";
constexpr UINT_PTR kTimerRefreshId = 1;
constexpr int kHotkeyId = 1;

constexpr UINT kMsgUpdateCheckDone = WM_APP + 10;
constexpr UINT kMsgUpdateInstallDone = WM_APP + 11;

constexpr int kLogicalWidth = 468;
constexpr int kLogicalHeight = 426;

constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmWindowCornerPreference = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmCornerRound = 2;

constexpr COLORREF kColBg = RGB(18, 20, 24);
constexpr COLORREF kColCard = RGB(26, 29, 36);
constexpr COLORREF kColBorder = RGB(45, 50, 62);
constexpr COLORREF kColText = RGB(236, 240, 246);
constexpr COLORREF kColMuted = RGB(148, 158, 174);
constexpr COLORREF kColAccent = RGB(56, 139, 253);
constexpr COLORREF kColAccentHover = RGB(84, 158, 255);
constexpr COLORREF kColBtn = RGB(36, 41, 51);
constexpr COLORREF kColBtnHover = RGB(48, 55, 68);
constexpr COLORREF kColDanger = RGB(204, 58, 58);
constexpr COLORREF kColActive = RGB(66, 146, 255);
constexpr COLORREF kColModified = RGB(232, 168, 56);
constexpr COLORREF kColStandby = RGB(56, 189, 178);
constexpr COLORREF kColTrack = RGB(34, 38, 48);
constexpr COLORREF kColOk = RGB(62, 196, 128);
constexpr COLORREF kColWarn = RGB(232, 168, 56);

void draw_round_rect(HDC hdc, const RECT& r, int radius, COLORREF fill, COLORREF border) {
    gdi::UniqueBrush brush(CreateSolidBrush(fill));
    gdi::UniquePen pen(CreatePen(PS_SOLID, 1, border));
    HGDIOBJ old_b = SelectObject(hdc, brush.get());
    HGDIOBJ old_p = SelectObject(hdc, pen.get());
    RoundRect(hdc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(hdc, old_p);
    SelectObject(hdc, old_b);
}

}  // namespace

MainWindow::MainWindow(MemoryEngine& engine, AppConfig& config, std::wstring ini_path)
    : engine_(engine),
      config_(config),
      ini_path_(std::move(ini_path)),
      status_line_(std::format(L"{} v{} | Ready. Hotkey: Ctrl+Alt+R", kAppName, kAppVersionW)) {}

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

    const DWORD style = WS_POPUP | WS_MINIMIZEBOX | WS_SYSMENU;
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
    SetWindowPos(hwnd_, nullptr, cx, cy, scaled_w, scaled_h, SWP_NOZORDER);

    recreate_fonts();
    rebuild_layout();

    if (!start_minimized) {
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
    } else {
        trim_self_working_set();
    }
    return true;
}

void MainWindow::apply_frameless_chrome() const {
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));

    const DWORD corner = kDwmCornerRound;
    DwmSetWindowAttribute(hwnd_, kDwmWindowCornerPreference, &corner, sizeof(corner));

    const COLORREF border = kColBorder;
    DwmSetWindowAttribute(hwnd_, kDwmBorderColor, &border, sizeof(border));
}

void MainWindow::recreate_fonts() {
    auto make_font = [&](int pt, int weight) {
        return gdi::UniqueFont(CreateFontW(
            -MulDiv(pt, static_cast<int>(dpi_), 72),
            0,
            0,
            0,
            weight,
            FALSE,
            FALSE,
            FALSE,
            DEFAULT_CHARSET,
            OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS,
            CLEARTYPE_QUALITY,
            DEFAULT_PITCH | FF_SWISS,
            L"Segoe UI"
        ));
    };

    font_big_ = make_font(20, FW_BOLD);
    font_body_ = make_font(9, FW_NORMAL);
    font_small_ = make_font(8, FW_NORMAL);
}

void MainWindow::rebuild_layout() {
    items_.clear();

    const int w = sx(kLogicalWidth);
    const int pad = sx(18);
    const int full_w = w - pad * 2;
    const int gap = sx(10);
    const int half_w = (full_w - gap) / 2;

    const int card_right = w - pad;
    const int ctrl_y = sx(22);
    const int ctrl_h = sx(20);
    const int ctrl_w = sx(24);
    items_.push_back({
        ControlId::BtnMinimize,
        {card_right - sx(64), ctrl_y, card_right - sx(64) + ctrl_w, ctrl_y + ctrl_h},
        L"-",
        true,
        false,
        true,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnClose,
        {card_right - sx(36), ctrl_y, card_right - sx(36) + ctrl_w, ctrl_y + ctrl_h},
        L"x",
        true,
        false,
        true,
        true,
        false
    });

    const int btn_y = sx(156);
    const int btn_h = sx(36);
    items_.push_back({
        ControlId::BtnSafeClean,
        {pad, btn_y, pad + half_w, btn_y + btn_h},
        L"Safe Clean (Game-Friendly)",
        true,
        true,
        false,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnDeepClean,
        {pad + half_w + gap, btn_y, pad + full_w, btn_y + btn_h},
        L"Deep Clean (Selected)",
        true,
        false,
        false,
        false,
        false
    });

    const int chk_y0 = sx(222);
    const int chk_h = sx(24);
    const int chk_step = sx(26);

    auto add_chk = [&](ControlId id, int col, int row, const wchar_t* label, bool checked) {
        const int x = pad + col * (half_w + gap);
        const int y = chk_y0 + row * chk_step;
        items_.push_back({id, {x, y, x + half_w, y + chk_h}, label, false, false, false, false, checked});
    };

    add_chk(ControlId::ChkWorkingSets, 0, 0, L"Working Sets", config_.deep_clean.working_sets);
    add_chk(ControlId::ChkFileCache, 1, 0, L"System File Cache", config_.deep_clean.system_file_cache);
    add_chk(ControlId::ChkModified, 0, 1, L"Modified Page List", config_.deep_clean.modified_list);
    add_chk(ControlId::ChkStandby, 1, 1, L"Standby Page List", config_.deep_clean.standby_list);
    add_chk(ControlId::ChkCombine, 0, 2, L"Combine Physical Pages", config_.deep_clean.combine_pages);
    add_chk(ControlId::ChkRegistry, 1, 2, L"Registry Cache", config_.deep_clean.registry_cache);

    const int auto_y = sx(326);
    items_.push_back({
        ControlId::ChkAutoClean,
        {pad, auto_y, pad + half_w, auto_y + chk_h},
        L"Smart Auto-Clean",
        false,
        false,
        false,
        false,
        config_.auto_clean_enabled
    });
    items_.push_back({
        ControlId::ChkPauseFullscreen,
        {pad + half_w + gap, auto_y, pad + full_w, auto_y + chk_h},
        L"Pause in Fullscreen",
        false,
        false,
        false,
        false,
        config_.pause_in_fullscreen
    });

    const int util_y = sx(356);
    const int util_h = sx(24);
    const int ini_w = sx(70);
    const int upd_w = sx(106);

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
        {pad + full_w - ini_w - sx(8) - upd_w, util_y, pad + full_w - ini_w - sx(8), util_y + util_h},
        upd_label,
        true,
        upd_primary,
        false,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnOpenIni,
        {pad + full_w - ini_w, util_y, pad + full_w, util_y + util_h},
        L"Edit INI",
        true,
        false,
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
    const int w = client.right - client.left;
    const int h = client.bottom - client.top;

    gdi::MemDC mem_dc(hdc);
    gdi::UniqueBitmap back_buf(CreateCompatibleBitmap(hdc, w, h));
    HGDIOBJ old_bmp = SelectObject(mem_dc.get(), back_buf.get());
    HDC g = mem_dc.get();

    gdi::UniqueBrush bg_brush(CreateSolidBrush(kColBg));
    FillRect(g, &client, bg_brush.get());
    {
        gdi::UniquePen frame_pen(CreatePen(PS_SOLID, 1, kColBorder));
        HGDIOBJ old_p = SelectObject(g, frame_pen.get());
        HGDIOBJ old_b = SelectObject(g, GetStockObject(NULL_BRUSH));
        Rectangle(g, 0, 0, w, h);
        SelectObject(g, old_b);
        SelectObject(g, old_p);
    }
    SetBkMode(g, TRANSPARENT);

    const int pad = sx(18);
    const int card_r = sx(10);

    RECT top_card{pad, sx(14), w - pad, sx(144)};
    draw_round_rect(g, top_card, card_r, kColCard, kColBorder);

    HGDIOBJ old_font = SelectObject(g, font_big_.get());
    SetTextColor(g, kColText);
    const std::wstring pct_str = std::format(L"{}%", snap_.memory_load_percent);
    RECT pct_rc{top_card.left + sx(14), top_card.top + sx(10), top_card.left + sx(108), top_card.top + sx(52)};
    DrawTextW(g, pct_str.c_str(), -1, &pct_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    SelectObject(g, font_body_.get());
    SetTextColor(g, kColMuted);
    const uint64_t used_phys =
        (snap_.total_phys_bytes >= snap_.avail_phys_bytes)
            ? (snap_.total_phys_bytes - snap_.avail_phys_bytes)
            : 0;
    const std::wstring phys_str = std::format(
        L"{} / {} used",
        MemoryEngine::format_bytes(used_phys),
        MemoryEngine::format_bytes(snap_.total_phys_bytes)
    );
    RECT phys_rc{top_card.left + sx(108), top_card.top + sx(12), top_card.right - sx(136), top_card.top + sx(32)};
    DrawTextW(g, phys_str.c_str(), -1, &phys_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    const std::wstring cache_str = snap_.has_file_cache
        ? std::format(L"File Cache: {}", MemoryEngine::format_bytes(snap_.file_cache_bytes))
        : L"File Cache: N/A";
    RECT cache_rc{top_card.left + sx(108), top_card.top + sx(32), top_card.right - sx(14), top_card.top + sx(50)};
    DrawTextW(g, cache_str.c_str(), -1, &cache_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const bool ready = engine_.is_elevated() && engine_.has_profile_priv();
    RECT badge_rc{top_card.right - sx(130), top_card.top + sx(8), top_card.right - sx(72), top_card.top + sx(28)};
    draw_round_rect(g, badge_rc, sx(6), kColBg, ready ? kColOk : kColWarn);
    SelectObject(g, font_small_.get());
    SetTextColor(g, ready ? kColOk : kColWarn);
    DrawTextW(g, ready ? L"ADMIN" : L"LIMITED", -1, &badge_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    RECT bar_rc{top_card.left + sx(14), top_card.top + sx(62), top_card.right - sx(14), top_card.top + sx(80)};
    draw_round_rect(g, bar_rc, sx(6), kColTrack, kColBorder);

    if (snap_.total_phys_bytes > 0) {
        const int inner_w = static_cast<int>(bar_rc.right - bar_rc.left) - 2;
        const auto seg_w = [&](uint64_t bytes) -> int {
            return static_cast<int>(
                (static_cast<double>(bytes) / static_cast<double>(snap_.total_phys_bytes)) * inner_w
            );
        };

        int x = static_cast<int>(bar_rc.left) + 1;
        auto draw_seg = [&](uint64_t bytes, COLORREF col) {
            const int max_w = std::max<int>(0, static_cast<int>(bar_rc.right - 1) - x);
            const int sw = std::clamp<int>(seg_w(bytes), 0, max_w);
            if (sw <= 0) {
                return;
            }
            RECT sr{x, bar_rc.top + 1, x + sw, bar_rc.bottom - 1};
            gdi::UniqueBrush br(CreateSolidBrush(col));
            FillRect(g, &sr, br.get());
            x += sw;
        };

        draw_seg(snap_.active_bytes, kColActive);
        draw_seg(snap_.modified_bytes, kColModified);
        draw_seg(snap_.standby_bytes, kColStandby);
    }

    SelectObject(g, font_small_.get());
    const int leg_y1 = top_card.top + sx(90);
    const int leg_y2 = top_card.top + sx(108);
    const int col2_x = top_card.left + sx(216);

    auto draw_legend = [&](int lx, int ly, COLORREF dot, const std::wstring& txt) {
        RECT d{lx, ly + sx(4), lx + sx(8), ly + sx(12)};
        gdi::UniqueBrush br(CreateSolidBrush(dot));
        FillRect(g, &d, br.get());
        SetTextColor(g, kColMuted);
        RECT tr{lx + sx(13), ly, lx + sx(200), ly + sx(16)};
        DrawTextW(g, txt.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    };

    draw_legend(top_card.left + sx(14), leg_y1, kColActive,
                L"Active: " + MemoryEngine::format_bytes(snap_.active_bytes));
    draw_legend(col2_x, leg_y1, kColStandby,
                L"Standby: " + MemoryEngine::format_bytes(snap_.standby_bytes));
    draw_legend(top_card.left + sx(14), leg_y2, kColModified,
                L"Modified: " + MemoryEngine::format_bytes(snap_.modified_bytes));
    draw_legend(col2_x, leg_y2, kColTrack,
                L"Free+Zero: " + MemoryEngine::format_bytes(snap_.free_zero_bytes));

    SelectObject(g, font_small_.get());
    SetTextColor(g, kColMuted);
    RECT sec1{pad, sx(202), w - pad, sx(218)};
    DrawTextW(g, L"DEEP CLEAN TARGETS", -1, &sec1, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    RECT sec2{pad, sx(306), w - pad, sx(322)};
    DrawTextW(g, L"SMART AUTO-CLEAN", -1, &sec2, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    const std::wstring thresh_str = std::format(
        L"RAM >= {}% | Standby >= {} MB | {}s",
        config_.auto_ram_percent_threshold,
        config_.auto_standby_mb_threshold,
        config_.auto_cooldown_seconds
    );
    RECT thresh_rc{pad, sx(356), w - pad - sx(190), sx(380)};
    DrawTextW(g, thresh_str.c_str(), -1, &thresh_rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    for (const auto& item : items_) {
        const bool hot = (item.id == hovered_id_);
        if (item.is_window_ctrl) {
            const COLORREF fill = hot ? (item.is_danger_hover ? kColDanger : kColBtnHover) : kColBg;
            const COLORREF border = hot ? fill : kColBorder;
            draw_round_rect(g, item.rect, sx(5), fill, border);
            SelectObject(g, font_small_.get());
            SetTextColor(g, hot ? RGB(255, 255, 255) : kColMuted);
            RECT r = item.rect;
            DrawTextW(g, item.label.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else if (item.is_button) {
            SelectObject(g, (item.id == ControlId::BtnUpdate || item.id == ControlId::BtnOpenIni)
                                ? font_small_.get()
                                : font_body_.get());
            COLORREF fill = item.is_primary ? (hot ? kColAccentHover : kColAccent)
                                            : (hot ? kColBtnHover : kColBtn);
            COLORREF border = item.is_primary ? fill : kColBorder;
            draw_round_rect(g, item.rect, sx(8), fill, border);
            SetTextColor(g, kColText);
            RECT r = item.rect;
            DrawTextW(g, item.label.c_str(), -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        } else {
            SelectObject(g, font_body_.get());
            const int box = sx(15);
            const int by = item.rect.top + ((item.rect.bottom - item.rect.top) - box) / 2;
            RECT br{item.rect.left, by, item.rect.left + box, by + box};
            draw_round_rect(
                g,
                br,
                sx(4),
                item.checked ? kColAccent : kColCard,
                (hot || item.checked) ? kColAccent : kColBorder
            );
            if (item.checked) {
                gdi::UniquePen check_pen(CreatePen(PS_SOLID, std::max<int>(2, sx(2)), RGB(255, 255, 255)));
                HGDIOBJ old_p = SelectObject(g, check_pen.get());
                MoveToEx(g, br.left + sx(3), br.top + sx(8), nullptr);
                LineTo(g, br.left + sx(6), br.top + sx(11));
                LineTo(g, br.left + sx(12), br.top + sx(4));
                SelectObject(g, old_p);
            }

            SetTextColor(g, hot ? kColText : RGB(214, 220, 232));
            RECT tr{br.right + sx(8), item.rect.top, item.rect.right, item.rect.bottom};
            DrawTextW(g, item.label.c_str(), -1, &tr, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
        }
    }

    RECT foot{pad, sx(390), w - pad, sx(414)};
    draw_round_rect(g, foot, sx(6), kColCard, kColBorder);
    SelectObject(g, font_small_.get());
    SetTextColor(g, kColMuted);
    RECT foot_txt{foot.left + sx(10), foot.top, foot.right - sx(10), foot.bottom};
    DrawTextW(g, status_line_.c_str(), -1, &foot_txt, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);

    SelectObject(g, old_font);
    BitBlt(hdc, 0, 0, w, h, g, 0, 0, SRCCOPY);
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
        case WM_CREATE: {
            {
                std::lock_guard<std::mutex> lock(update_bridge_->mu);
                update_bridge_->hwnd = hwnd_;
            }
            msg_taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
            apply_frameless_chrome();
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
            recreate_fonts();
            rebuild_layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case kMsgUpdateCheckDone: {
            std::unique_ptr<UpdateInfo> info(reinterpret_cast<UpdateInfo*>(lparam));
            update_busy_ = false;
            if (info && info->success) {
                if (info->update_available) {
                    pending_update_ = *info;
                    status_line_ = std::format(L"Update {} available. Click Install", info->latest_tag);
                } else if (!update_silent_check_) {
                    status_line_ = std::format(L"Up to date ({} v{})", kAppName, kAppVersionW);
                }
            } else if (!update_silent_check_) {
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
