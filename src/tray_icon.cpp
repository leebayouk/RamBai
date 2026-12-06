#include "tray_icon.hpp"

#include <objidl.h>

#include <algorithm>
#include <cstring>
#include <cwchar>
#include <format>
#include <memory>
#include <vector>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus

#include <gdiplus.h>

namespace rambai {

namespace {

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

}  // namespace

HICON TrayIcon::render_percent_icon(uint32_t percent) {
    const int size = GetSystemMetrics(SM_CXSMICON);
    const int dim = (size >= 16 && size <= 64) ? size : 16;

    HDC screen_dc = GetDC(nullptr);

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

    if (!color_bmp || !mask_bmp || !bits) {
        return LoadIconW(nullptr, IDI_APPLICATION);
    }

    std::memset(bits, 0, static_cast<size_t>(dim) * static_cast<size_t>(dim) * 4u);

    {
        Gdiplus::Bitmap canvas(
            dim,
            dim,
            dim * 4,
            PixelFormat32bppPARGB,
            static_cast<BYTE*>(bits)
        );
        Gdiplus::Graphics g(&canvas);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

        Gdiplus::Color top_col(255, 28, 158, 102);
        Gdiplus::Color bot_col(255, 18, 114, 74);
        if (percent >= 85) {
            top_col = Gdiplus::Color(255, 224, 68, 68);
            bot_col = Gdiplus::Color(255, 168, 38, 42);
        } else if (percent >= 70) {
            top_col = Gdiplus::Color(255, 226, 156, 36);
            bot_col = Gdiplus::Color(255, 174, 112, 18);
        }

        const auto fdim = static_cast<Gdiplus::REAL>(dim);
        const Gdiplus::RectF bg_rc(0.0f, 0.0f, fdim, fdim);
        Gdiplus::GraphicsPath bg_path;
        add_rounded_rect(bg_path, bg_rc, fdim * 0.22f);

        Gdiplus::LinearGradientBrush bg_brush(
            Gdiplus::PointF(0.0f, 0.0f),
            Gdiplus::PointF(0.0f, fdim),
            top_col,
            bot_col
        );
        g.FillPath(&bg_brush, &bg_path);

        const uint32_t clamped = std::min<uint32_t>(percent, 99);
        const std::wstring text = std::format(L"{}", clamped);

        std::unique_ptr<Gdiplus::StringFormat> fmt(
            Gdiplus::StringFormat::GenericTypographic()->Clone()
        );
        fmt->SetAlignment(Gdiplus::StringAlignmentCenter);
        fmt->SetLineAlignment(Gdiplus::StringAlignmentCenter);
        fmt->SetFormatFlags(
            fmt->GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap | Gdiplus::StringFormatFlagsNoClip
        );

        Gdiplus::FontFamily family(L"Segoe UI");
        const int font_style = Gdiplus::FontStyleBold;

        // Pick the largest pixel size that fits cleanly inside the tray icon without clipping.
        Gdiplus::REAL px = fdim * (clamped < 10 ? 0.90f : 0.80f);
        Gdiplus::RectF measured{};
        for (int attempt = 0; attempt < 8; ++attempt) {
            Gdiplus::Font test_font(&family, px, font_style, Gdiplus::UnitPixel);
            g.MeasureString(
                text.c_str(),
                static_cast<INT>(text.size()),
                &test_font,
                Gdiplus::PointF(0.0f, 0.0f),
                fmt.get(),
                &measured
            );
            if (measured.Width <= fdim - 0.5f) {
                break;
            }
            px -= std::max(0.5f, fdim * 0.04f);
        }

        Gdiplus::Font font(&family, px, font_style, Gdiplus::UnitPixel);
        const Gdiplus::RectF text_rc(-1.0f, -0.5f, fdim + 2.0f, fdim + 1.0f);
        const Gdiplus::RectF shadow_rc(-1.0f, 0.5f, fdim + 2.0f, fdim + 1.0f);

        Gdiplus::SolidBrush shadow_brush(Gdiplus::Color(110, 0, 0, 0));
        Gdiplus::SolidBrush text_brush(Gdiplus::Color(255, 255, 255, 255));
        g.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, shadow_rc, fmt.get(), &shadow_brush);
        g.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, text_rc, fmt.get(), &text_brush);
    }

    ICONINFO ii{};
    ii.fIcon = TRUE;
    ii.hbmColor = color_bmp.get();
    ii.hbmMask = mask_bmp.get();
    return CreateIconIndirect(&ii);
}

bool TrayIcon::create(HWND owner, uint32_t initial_percent, const std::wstring& tooltip) {
    destroy();

    nid_ = {};
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = owner;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = kMsgTrayIcon;

    current_icon_.reset(render_percent_icon(initial_percent));
    nid_.hIcon = current_icon_.get();
    wcsncpy_s(nid_.szTip, tooltip.c_str(), _TRUNCATE);

    added_ = (Shell_NotifyIconW(NIM_ADD, &nid_) == TRUE);
    if (added_) {
        last_percent_ = initial_percent;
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
}

void TrayIcon::update(uint32_t percent, const std::wstring& tooltip) {
    if (!added_) {
        return;
    }

    nid_.uFlags = NIF_TIP;
    wcsncpy_s(nid_.szTip, tooltip.c_str(), _TRUNCATE);

    if (percent != last_percent_) {
        current_icon_.reset(render_percent_icon(percent));
        nid_.hIcon = current_icon_.get();
        nid_.uFlags |= NIF_ICON;
        last_percent_ = percent;
    }

    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void TrayIcon::show_context_menu(
    HWND owner,
    bool window_visible,
    bool auto_enabled,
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
    AppendMenuW(menu, MF_STRING, kCmdCheckUpdate, update_label.c_str());
    AppendMenuW(menu, MF_STRING, kCmdOpenIni, L"Edit RamBai.ini");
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
