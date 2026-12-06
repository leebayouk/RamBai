#include "tray_icon.hpp"

#include <wrl/client.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <format>
#include <vector>

namespace rambai {

using Microsoft::WRL::ComPtr;

HICON TrayIcon::render_percent_icon(uint32_t percent, uint32_t critical_threshold) const {
    const int size = GetSystemMetrics(SM_CXSMICON);
    const int dim = (size >= 16 && size <= 64) ? size : 16;

    HDC screen_dc = GetDC(nullptr);
    gdi::MemDC mem_dc(screen_dc);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = dim;
    bmi.bmiHeader.biHeight = -dim;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    gdi::UniqueBitmap color_bmp(
        CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0)
    );
    ReleaseDC(nullptr, screen_dc);

    const size_t mask_stride = static_cast<size_t>(((dim + 15) / 16) * 2);
    std::vector<BYTE> mask_bytes(mask_stride * static_cast<size_t>(dim), 0);
    gdi::UniqueBitmap mask_bmp(CreateBitmap(dim, dim, 1, 1, mask_bytes.data()));

    if (!mem_dc || !color_bmp || !mask_bmp || !bits || !d2d_factory_ || !dwrite_factory_) {
        return LoadIconW(nullptr, IDI_APPLICATION);
    }

    std::memset(bits, 0, static_cast<size_t>(dim) * static_cast<size_t>(dim) * 4u);
    HGDIOBJ old_bmp = SelectObject(mem_dc.get(), color_bmp.get());

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT
    );

    ComPtr<ID2D1DCRenderTarget> rt;
    if (SUCCEEDED(d2d_factory_->CreateDCRenderTarget(&props, &rt))) {
        const RECT bind_rc{0, 0, dim, dim};
        if (SUCCEEDED(rt->BindDC(mem_dc.get(), &bind_rc))) {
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
                    rt->SetTextRenderingParams(crisp_params.Get());
                }
            }
            rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

            rt->BeginDraw();
            rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

            const uint32_t crit = std::clamp<uint32_t>(critical_threshold, 50, 99);
            const uint32_t warn = (crit > 15) ? (crit - 15) : 35;

            D2D1_COLOR_F top_col = D2D1::ColorF(28.0f / 255.0f, 162.0f / 255.0f, 104.0f / 255.0f, 1.0f);
            D2D1_COLOR_F bot_col = D2D1::ColorF(18.0f / 255.0f, 114.0f / 255.0f, 74.0f / 255.0f, 1.0f);
            if (percent >= crit) {
                top_col = D2D1::ColorF(228.0f / 255.0f, 68.0f / 255.0f, 72.0f / 255.0f, 1.0f);
                bot_col = D2D1::ColorF(170.0f / 255.0f, 38.0f / 255.0f, 44.0f / 255.0f, 1.0f);
            } else if (percent >= warn) {
                top_col = D2D1::ColorF(228.0f / 255.0f, 158.0f / 255.0f, 36.0f / 255.0f, 1.0f);
                bot_col = D2D1::ColorF(176.0f / 255.0f, 112.0f / 255.0f, 18.0f / 255.0f, 1.0f);
            }

            const float fdim = static_cast<float>(dim);
            const D2D1_GRADIENT_STOP stops[2] = {{0.0f, top_col}, {1.0f, bot_col}};
            ComPtr<ID2D1GradientStopCollection> stop_coll;
            ComPtr<ID2D1LinearGradientBrush> bg_brush;
            if (SUCCEEDED(rt->CreateGradientStopCollection(stops, 2, &stop_coll)) &&
                SUCCEEDED(rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(0.0f, fdim)),
                    stop_coll.Get(),
                    &bg_brush
                ))) {
                const float r = fdim * 0.22f;
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(0.0f, 0.0f, fdim, fdim), r, r), bg_brush.Get());
            }

            const uint32_t clamped = std::min<uint32_t>(percent, 99);
            const std::wstring text = std::format(L"{}", clamped);

            float px = fdim * (clamped < 10 ? 0.88f : 0.78f);
            ComPtr<IDWriteTextLayout> best_layout;
            for (int attempt = 0; attempt < 8; ++attempt) {
                ComPtr<IDWriteTextFormat> fmt;
                if (FAILED(dwrite_factory_->CreateTextFormat(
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

                ComPtr<IDWriteTextLayout> layout;
                if (FAILED(dwrite_factory_->CreateTextLayout(
                        text.c_str(),
                        static_cast<UINT32>(text.size()),
                        fmt.Get(),
                        fdim + 4.0f,
                        fdim + 2.0f,
                        &layout
                    ))) {
                    break;
                }

                DWRITE_TEXT_METRICS metrics{};
                layout->GetMetrics(&metrics);
                best_layout = layout;
                if (metrics.widthIncludingTrailingWhitespace <= fdim - 0.5f) {
                    break;
                }
                px -= std::max(0.5f, fdim * 0.04f);
            }

            if (best_layout) {
                ComPtr<ID2D1SolidColorBrush> shadow_brush;
                ComPtr<ID2D1SolidColorBrush> text_brush;
                rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.45f), &shadow_brush);
                rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &text_brush);
                if (shadow_brush && text_brush) {
                    rt->DrawTextLayout(D2D1::Point2F(-2.0f, 0.0f), best_layout.Get(), shadow_brush.Get());
                    rt->DrawTextLayout(D2D1::Point2F(-2.0f, -1.0f), best_layout.Get(), text_brush.Get());
                }
            }

            rt->EndDraw();
        }
    }

    SelectObject(mem_dc.get(), old_bmp);

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color_bmp.get();
    ii.hbmMask = mask_bmp.get();
    return CreateIconIndirect(&ii);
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
    d2d_factory_ = d2d_factory;
    dwrite_factory_ = dwrite_factory;

    nid_ = {};
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = owner;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = kMsgTrayIcon;

    current_icon_.reset(render_percent_icon(initial_percent, critical_threshold));
    nid_.hIcon = current_icon_.get();
    wcsncpy_s(nid_.szTip, tooltip.c_str(), _TRUNCATE);

    added_ = (Shell_NotifyIconW(NIM_ADD, &nid_) == TRUE);
    if (added_) {
        last_percent_ = initial_percent;
        last_threshold_ = critical_threshold;
    }
    return added_;
}

void TrayIcon::destroy() noexcept {
    if (added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        added_ = false;
    }
    current_icon_.reset();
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
        current_icon_.reset(render_percent_icon(percent, critical_threshold));
        nid_.hIcon = current_icon_.get();
        nid_.uFlags |= NIF_ICON;
        last_percent_ = percent;
        last_threshold_ = critical_threshold;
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
    TrackPopupMenuEx(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, owner, nullptr);
    PostMessageW(owner, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

}  // namespace rambai
