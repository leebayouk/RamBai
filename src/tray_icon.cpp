#include "tray_icon.hpp"

#include <algorithm>
#include <cwchar>
#include <format>

namespace rambai {

HICON TrayIcon::render_percent_icon(uint32_t percent) {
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
    gdi::UniqueBitmap mask_bmp(CreateBitmap(dim, dim, 1, 1, nullptr));
    ReleaseDC(nullptr, screen_dc);

    if (!mem_dc || !color_bmp || !mask_bmp) {
        return LoadIconW(nullptr, IDI_APPLICATION);
    }

    HGDIOBJ old_bmp = SelectObject(mem_dc.get(), color_bmp.get());

    COLORREF bg_color = RGB(24, 138, 88);
    if (percent >= 85) {
        bg_color = RGB(204, 58, 58);
    } else if (percent >= 70) {
        bg_color = RGB(202, 138, 28);
    }

    gdi::UniqueBrush bg(CreateSolidBrush(bg_color));
    RECT rc{0, 0, dim, dim};
    FillRect(mem_dc.get(), &rc, bg.get());

    const uint32_t clamped = std::min<uint32_t>(percent, 99);
    const std::wstring text = std::format(L"{}", clamped);

    gdi::UniqueFont font(CreateFontW(
        -MulDiv(dim <= 16 ? 8 : 9, dim, 16),
        0,
        0,
        0,
        FW_BOLD,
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

    HGDIOBJ old_font = SelectObject(mem_dc.get(), font.get());
    SetBkMode(mem_dc.get(), TRANSPARENT);
    SetTextColor(mem_dc.get(), RGB(255, 255, 255));
    DrawTextW(mem_dc.get(), text.c_str(), -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    if (bits) {
        auto* px = static_cast<uint32_t*>(bits);
        const size_t total = static_cast<size_t>(dim) * static_cast<size_t>(dim);
        for (size_t i = 0; i < total; ++i) {
            px[i] |= 0xFF000000u;
        }
    }

    SelectObject(mem_dc.get(), old_font);
    SelectObject(mem_dc.get(), old_bmp);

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
