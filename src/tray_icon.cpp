#include "tray_icon.hpp"

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <vector>

namespace rambai {

using Microsoft::WRL::ComPtr;

namespace {

HICON make_fallback_icon() noexcept {
    HICON shared = LoadIconW(nullptr, IDI_APPLICATION);
    return shared ? CopyIcon(shared) : nullptr;
}

ComPtr<ID2D1LinearGradientBrush> make_vertical_gradient(
    ID2D1RenderTarget* rt,
    float fdim,
    D2D1_COLOR_F top_col,
    D2D1_COLOR_F bot_col
) {
    const D2D1_GRADIENT_STOP stops[2] = {{0.0f, top_col}, {1.0f, bot_col}};
    ComPtr<ID2D1GradientStopCollection> coll;
    ComPtr<ID2D1LinearGradientBrush> brush;
    if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &coll))) {
        rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, fdim)),
            coll.Get(),
            &brush
        );
    }
    return brush;
}

ComPtr<IDWriteTextFormat> calibrate_tray_format(
    IDWriteFactory* dwrite,
    float fdim,
    const wchar_t* sample,
    float start_ratio
) {
    float px = fdim * start_ratio;
    ComPtr<IDWriteTextFormat> best_fmt;
    for (int attempt = 0; attempt < 8; ++attempt) {
        ComPtr<IDWriteTextFormat> fmt;
        if (FAILED(dwrite->CreateTextFormat(
                L"Segoe UI",
                nullptr,
                DWRITE_FONT_WEIGHT_BOLD,
                DWRITE_FONT_STYLE_NORMAL,
                DWRITE_FONT_STRETCH_CONDENSED,
                px,
                L"en-us",
                &fmt
            ))) {
            break;
        }
        fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);

        best_fmt = fmt;
        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(dwrite->CreateTextLayout(
                sample,
                static_cast<UINT32>(std::wcslen(sample)),
                fmt.Get(),
                fdim + 4.0f,
                fdim + 2.0f,
                &layout
            ))) {
            break;
        }
        DWRITE_TEXT_METRICS metrics{};
        if (SUCCEEDED(layout->GetMetrics(&metrics)) &&
            metrics.widthIncludingTrailingWhitespace <= fdim - 0.5f) {
            break;
        }
        px -= std::max(0.5f, fdim * 0.04f);
    }
    return best_fmt;
}

}  // namespace

int TrayIcon::query_icon_dim() const noexcept {
    int size = 0;
    if (owner_) {
        const UINT dpi = GetDpiForWindow(owner_);
        if (dpi != 0) {
            size = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
        }
    }
    if (size <= 0) {
        size = GetSystemMetrics(SM_CXSMICON);
    }
    return (size >= 16 && size <= 64) ? size : 16;
}

void TrayIcon::release_render_surface() noexcept {
    fmt_double_.Reset();
    fmt_single_.Reset();
    grad_crit_.Reset();
    grad_warn_.Reset();
    grad_ok_.Reset();
    text_brush_.Reset();
    shadow_brush_.Reset();
    rt_.Reset();
    if (color_bmp_) {
        DeleteObject(color_bmp_);
        color_bmp_ = nullptr;
    }
    if (mask_bmp_) {
        DeleteObject(mask_bmp_);
        mask_bmp_ = nullptr;
    }
    if (mem_dc_) {
        DeleteDC(mem_dc_);
        mem_dc_ = nullptr;
    }
    color_bits_ = nullptr;
    surface_dim_ = 0;
}

bool TrayIcon::ensure_render_surface(int dim) {
    if (surface_dim_ == dim && mem_dc_ && color_bmp_ && mask_bmp_ && color_bits_ &&
        rt_ && shadow_brush_ && text_brush_ && grad_ok_ && grad_warn_ && grad_crit_ &&
        fmt_single_ && fmt_double_) {
        return true;
    }
    release_render_surface();

    if (!d2d_factory_ || !dwrite_factory_) {
        return false;
    }

    HDC screen_dc = GetDC(nullptr);
    mem_dc_ = CreateCompatibleDC(screen_dc);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = dim;
    bmi.bmiHeader.biHeight = -dim;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    color_bmp_ = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &color_bits_, nullptr, 0);
    ReleaseDC(nullptr, screen_dc);

    const size_t mask_stride = static_cast<size_t>(((dim + 15) / 16) * 2);
    std::vector<BYTE> mask_bytes(mask_stride * static_cast<size_t>(dim), 0);
    mask_bmp_ = CreateBitmap(dim, dim, 1, 1, mask_bytes.data());

    if (!mem_dc_ || !color_bmp_ || !mask_bmp_ || !color_bits_) {
        release_render_surface();
        return false;
    }

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT
    );
    if (FAILED(d2d_factory_->CreateDCRenderTarget(&props, &rt_)) || !rt_) {
        release_render_surface();
        return false;
    }

    ComPtr<IDWriteRenderingParams> base_params;
    if (SUCCEEDED(dwrite_factory_->CreateRenderingParams(&base_params))) {
        ComPtr<IDWriteRenderingParams> crisp_params;
        if (SUCCEEDED(dwrite_factory_->CreateCustomRenderingParams(
                base_params->GetGamma(),
                1.0f,
                base_params->GetClearTypeLevel(),
                base_params->GetPixelGeometry(),
                DWRITE_RENDERING_MODE_NATURAL_SYMMETRIC,
                &crisp_params
            ))) {
            rt_->SetTextRenderingParams(crisp_params.Get());
        }
    }
    rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    const float fdim = static_cast<float>(dim);
    rt_->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.45f), &shadow_brush_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &text_brush_);
    grad_ok_ = make_vertical_gradient(
        rt_.Get(),
        fdim,
        D2D1::ColorF(28.0f / 255.0f, 162.0f / 255.0f, 104.0f / 255.0f, 1.0f),
        D2D1::ColorF(18.0f / 255.0f, 114.0f / 255.0f, 74.0f / 255.0f, 1.0f)
    );
    grad_warn_ = make_vertical_gradient(
        rt_.Get(),
        fdim,
        D2D1::ColorF(228.0f / 255.0f, 158.0f / 255.0f, 36.0f / 255.0f, 1.0f),
        D2D1::ColorF(176.0f / 255.0f, 112.0f / 255.0f, 18.0f / 255.0f, 1.0f)
    );
    grad_crit_ = make_vertical_gradient(
        rt_.Get(),
        fdim,
        D2D1::ColorF(228.0f / 255.0f, 68.0f / 255.0f, 72.0f / 255.0f, 1.0f),
        D2D1::ColorF(170.0f / 255.0f, 38.0f / 255.0f, 44.0f / 255.0f, 1.0f)
    );

    fmt_single_ = calibrate_tray_format(dwrite_factory_, fdim, L"8", 0.88f);
    fmt_double_ = calibrate_tray_format(dwrite_factory_, fdim, L"88", 0.78f);

    if (!shadow_brush_ || !text_brush_ || !grad_ok_ || !grad_warn_ || !grad_crit_ ||
        !fmt_single_ || !fmt_double_) {
        release_render_surface();
        return false;
    }

    surface_dim_ = dim;
    return true;
}

HICON TrayIcon::render_percent_icon(uint32_t percent, uint32_t critical_threshold, bool* ok_out) {
    if (ok_out) {
        *ok_out = false;
    }
    const int dim = query_icon_dim();

    for (int attempt = 0; attempt < 2; ++attempt) {
        if (!ensure_render_surface(dim)) {
            return make_fallback_icon();
        }

        std::memset(color_bits_, 0, static_cast<size_t>(dim) * static_cast<size_t>(dim) * 4u);
        HGDIOBJ old_bmp = SelectObject(mem_dc_, color_bmp_);
        bool drew_ok = false;
        bool need_recreate = false;

        const RECT bind_rc{0, 0, dim, dim};
        if (SUCCEEDED(rt_->BindDC(mem_dc_, &bind_rc))) {
            rt_->BeginDraw();
            rt_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

            const uint32_t crit = std::clamp<uint32_t>(critical_threshold, 50, 99);
            const uint32_t warn = (crit > 15) ? (crit - 15) : 35;

            ID2D1LinearGradientBrush* bg = grad_ok_.Get();
            if (percent >= crit) {
                bg = grad_crit_.Get();
            } else if (percent >= warn) {
                bg = grad_warn_.Get();
            }

            const float fdim = static_cast<float>(dim);
            const float r = fdim * 0.22f;
            rt_->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.0f, 0.0f, fdim, fdim), r, r), bg);

            const uint32_t clamped = std::min<uint32_t>(percent, 99);
            wchar_t digits[3]{};
            UINT32 digit_len = 0;
            if (clamped >= 10) {
                digits[digit_len++] = static_cast<wchar_t>(L'0' + (clamped / 10));
            }
            digits[digit_len++] = static_cast<wchar_t>(L'0' + (clamped % 10));
            IDWriteTextFormat* fmt = (digit_len == 1) ? fmt_single_.Get() : fmt_double_.Get();

            const D2D1_RECT_F shadow_rc = D2D1::RectF(-2.0f, 0.0f, fdim + 2.0f, fdim + 2.0f);
            const D2D1_RECT_F text_rc = D2D1::RectF(-2.0f, -1.0f, fdim + 2.0f, fdim + 1.0f);
            rt_->DrawTextW(digits, digit_len, fmt, shadow_rc, shadow_brush_.Get());
            rt_->DrawTextW(digits, digit_len, fmt, text_rc, text_brush_.Get());

            const HRESULT end_hr = rt_->EndDraw();
            if (end_hr == D2DERR_RECREATE_TARGET) {
                need_recreate = true;
            } else if (SUCCEEDED(end_hr)) {
                drew_ok = true;
            }
        } else {
            need_recreate = true;
        }

        SelectObject(mem_dc_, old_bmp);

        if (need_recreate) {
            release_render_surface();
            continue;
        }
        if (!drew_ok) {
            return make_fallback_icon();
        }

        ICONINFO ii{};
        ii.fIcon = TRUE;
        ii.hbmColor = color_bmp_;
        ii.hbmMask = mask_bmp_;
        if (HICON icon = CreateIconIndirect(&ii)) {
            if (ok_out) {
                *ok_out = true;
            }
            return icon;
        }
        return make_fallback_icon();
    }

    return make_fallback_icon();
}

bool TrayIcon::create(
    HWND owner,
    ID2D1Factory* d2d_factory,
    IDWriteFactory* dwrite_factory,
    uint32_t initial_percent,
    uint32_t critical_threshold,
    const std::wstring& tooltip
) {
    destroy();
    owner_ = owner;
    d2d_factory_ = d2d_factory;
    dwrite_factory_ = dwrite_factory;

    nid_ = {};
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = owner;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = kMsgTrayIcon;

    bool rendered_ok = false;
    current_icon_.reset(render_percent_icon(initial_percent, critical_threshold, &rendered_ok));
    nid_.hIcon = current_icon_.get();
    wcsncpy_s(nid_.szTip, tooltip.c_str(), _TRUNCATE);

    added_ = (Shell_NotifyIconW(NIM_ADD, &nid_) == TRUE);
    if (added_ && rendered_ok) {
        last_percent_ = initial_percent;
        last_threshold_ = critical_threshold;
    } else if (added_) {
        last_percent_ = 999;
    }
    return added_;
}

void TrayIcon::destroy() noexcept {
    if (added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        added_ = false;
    }
    current_icon_.reset();
    release_render_surface();
    owner_ = nullptr;
    last_percent_ = 999;
    last_threshold_ = 85;
}

void TrayIcon::update(uint32_t percent, uint32_t critical_threshold, const std::wstring& tooltip) {
    if (!added_) {
        return;
    }

    nid_.uFlags = NIF_TIP;
    wcsncpy_s(nid_.szTip, tooltip.c_str(), _TRUNCATE);

    if (percent != last_percent_ || critical_threshold != last_threshold_) {
        bool rendered_ok = false;
        current_icon_.reset(render_percent_icon(percent, critical_threshold, &rendered_ok));
        nid_.hIcon = current_icon_.get();
        nid_.uFlags |= NIF_ICON;
        if (rendered_ok) {
            last_percent_ = percent;
            last_threshold_ = critical_threshold;
        } else {
            last_percent_ = 999;
        }
    }

    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayIcon::refresh_icon() {
    if (!added_ || last_percent_ > 100) {
        return;
    }
    current_icon_.reset(render_percent_icon(last_percent_, last_threshold_));
    nid_.hIcon = current_icon_.get();
    nid_.uFlags = NIF_ICON;
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayIcon::show_context_menu(
    HWND owner,
    bool window_visible,
    bool auto_enabled,
    bool low_priority_standby_only,
    const std::wstring& update_label
) const {
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }

    AppendMenuW(menu, MF_STRING, kCmdShowHide, window_visible ? L"Hide Window" : L"Open RamBai");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdSafeClean, L"Safe Clean (Game-Friendly)");
    AppendMenuW(menu, MF_STRING, kCmdDeepClean, L"Deep Clean (Selected Targets)");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(
        menu,
        MF_STRING | (auto_enabled ? MF_CHECKED : MF_UNCHECKED),
        kCmdToggleAuto,
        L"Smart Auto-Clean"
    );
    AppendMenuW(
        menu,
        MF_STRING | (low_priority_standby_only ? MF_CHECKED : MF_UNCHECKED),
        kCmdToggleLowPrioStandby,
        L"Purge Low-Priority Standby Only"
    );
    AppendMenuW(menu, MF_STRING, kCmdOpenSettings, L"Settings");
    AppendMenuW(menu, MF_STRING, kCmdCheckUpdate, update_label.c_str());
    AppendMenuW(menu, MF_STRING, kCmdOpenIni, L"Edit Configuration File");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdExit, L"Exit");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(owner);
    TrackPopupMenuEx(menu, TPM_RIGHTBUTTON, pt.x, pt.y, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

}  // namespace rambai
