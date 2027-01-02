#include "main_window.hpp"

#include "resource.hpp"
#include "startup_task.hpp"
#include "version.hpp"

#include <dwmapi.h>
#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <numbers>

namespace rambai {

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWindowClassName[] = L"RamBaiMainWindowClass";
constexpr UINT_PTR kTimerRefreshId = 1;
constexpr UINT_PTR kTimerAnimId = 2;
constexpr UINT_PTR kTimerRepeatId = 3;
constexpr UINT_PTR kTimerTooltipId = 4;
constexpr UINT kAnimIntervalMs = 10;
constexpr UINT kSnowIntervalMs = 33;
constexpr UINT kSnowUnfocusedIntervalMs = 66;
constexpr UINT kRefreshFgMs = 1000;
constexpr ULONG kRefreshFgTolMs = 150;
constexpr UINT kRefreshBgMs = 2000;
constexpr ULONG kRefreshBgTolMs = 500;
constexpr UINT kRepeatInitialMs = 380;
constexpr UINT kRepeatFastMs = 85;
constexpr UINT kTooltipDelayMs = 400;
constexpr int kHotkeyId = 1;
constexpr size_t kMaxTopProcesses = 3;
constexpr size_t kMaxTextWidthCache = 64;

constexpr UINT kMsgUpdateCheckDone = WM_APP + 10;
constexpr UINT kMsgUpdateInstallDone = WM_APP + 11;
constexpr UINT kMsgCleanDone = WM_APP + 12;

struct CleanDonePayload {
    CleanReport report{};
    MemorySnapshot snap{};
    std::wstring tag;
};

constexpr int kLogicalWidth = 480;
constexpr int kLogicalHeight = 560;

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

uint32_t step_clamp_u32(uint32_t val, int32_t delta, uint32_t min_v, uint32_t max_v) noexcept {
    const int64_t next = static_cast<int64_t>(val) + static_cast<int64_t>(delta);
    return static_cast<uint32_t>(std::clamp<int64_t>(next, min_v, max_v));
}

D2D1_COLOR_F rgba(uint8_t r, uint8_t g, uint8_t b, float a = 1.0f) noexcept {
    return D2D1::ColorF(
        static_cast<float>(r) / 255.0f,
        static_cast<float>(g) / 255.0f,
        static_cast<float>(b) / 255.0f,
        a
    );
}

D2D1_COLOR_F lerp_color(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) noexcept {
    t = std::clamp(t, 0.0f, 1.0f);
    return D2D1::ColorF(
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t
    );
}

D2D1_COLOR_F scale_rgb(D2D1_COLOR_F c, float factor) noexcept {
    return D2D1::ColorF(
        std::clamp(c.r * factor, 0.0f, 1.0f),
        std::clamp(c.g * factor, 0.0f, 1.0f),
        std::clamp(c.b * factor, 0.0f, 1.0f),
        c.a
    );
}

D2D1_COLOR_F contrast_text_for(D2D1_COLOR_F bg) noexcept {
    const float luma = 0.2126f * bg.r + 0.7152f * bg.g + 0.0722f * bg.b;
    return (luma > 0.50f) ? rgba(12, 16, 22, 1.0f) : rgba(246, 249, 254, 1.0f);
}

bool damp_towards(float& current, float target, float speed, float dt, float eps = 0.002f) noexcept {
    const float diff = target - current;
    if (std::fabs(diff) <= eps) {
        if (current != target) {
            current = target;
            return true;
        }
        return false;
    }
    const float alpha = 1.0f - std::exp(-speed * dt);
    current += diff * alpha;
    return true;
}

D2D1_RECT_F to_d2d_rect(const RECT& r) noexcept {
    return D2D1::RectF(rf(r.left), rf(r.top), rf(r.right), rf(r.bottom));
}

void draw_rambai_logo(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid_brush,
    float x,
    float y,
    float s,
    float highlight_t,
    D2D1_COLOR_F accent
) {
    if (!solid_brush) {
        return;
    }

    const float pad = s * 0.04f;
    const float w = s - pad * 2.0f;
    const D2D1_RECT_F outer = D2D1::RectF(x + pad, y + pad, x + pad + w, y + pad + w);
    const float cr = s * 0.28f;

    solid_brush->SetColor(rgba(18, 24, 35, 1.0f));
    rt->FillRoundedRectangle(D2D1::RoundedRect(outer, cr, cr), solid_brush);

    const D2D1_COLOR_F bright_accent = D2D1::ColorF(
        std::min(1.0f, accent.r + 0.16f),
        std::min(1.0f, accent.g + 0.16f),
        std::min(1.0f, accent.b + 0.16f),
        1.0f
    );
    solid_brush->SetColor(lerp_color(accent, bright_accent, highlight_t));
    rt->DrawRoundedRectangle(
        D2D1::RoundedRect(outer, cr, cr),
        solid_brush,
        std::max(1.2f, s * 0.055f)
    );

    const float chip_x = x + s * 0.20f;
    const float chip_y = y + s * 0.30f;
    const float chip_w = s * 0.60f;
    const float chip_h = s * 0.36f;
    solid_brush->SetColor(accent);
    rt->FillRoundedRectangle(
        D2D1::RoundedRect(D2D1::RectF(chip_x, chip_y, chip_x + chip_w, chip_y + chip_h), s * 0.06f, s * 0.06f),
        solid_brush
    );

    solid_brush->SetColor(rgba(16, 20, 28, 1.0f));
    const float die_w = chip_w * 0.22f;
    const float die_h = chip_h * 0.56f;
    const float die_y = chip_y + (chip_h - die_h) * 0.5f;
    for (int i = 0; i < 3; ++i) {
        const float die_x = chip_x + chip_w * (0.09f + static_cast<float>(i) * 0.30f);
        rt->FillRoundedRectangle(
            D2D1::RoundedRect(D2D1::RectF(die_x, die_y, die_x + die_w, die_y + die_h), s * 0.03f, s * 0.03f),
            solid_brush
        );
    }

    solid_brush->SetColor(rgba(104, 224, 214, 1.0f));
    const float pin_w = std::max(1.2f, s * 0.065f);
    const float pin_h = std::max(1.8f, s * 0.11f);
    const float pin_y = chip_y + chip_h + s * 0.045f;
    for (int i = 0; i < 5; ++i) {
        const float pin_x = chip_x + chip_w * (0.06f + static_cast<float>(i) * 0.205f);
        rt->FillRectangle(D2D1::RectF(pin_x, pin_y, pin_x + pin_w, pin_y + pin_h), solid_brush);
    }
}

void draw_snowflake_icon(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* brush,
    ID2D1StrokeStyle* stroke,
    float cx,
    float cy,
    float r,
    D2D1_COLOR_F color
) {
    if (!brush) {
        return;
    }
    brush->SetColor(color);
    const float sw = std::max(1.25f, r * 0.20f);
    const float branch_pos = r * 0.60f;
    const float branch_len = r * 0.34f;
    for (int i = 0; i < 6; ++i) {
        const float ang = static_cast<float>(i) * (std::numbers::pi_v<float> / 3.0f);
        const float c = std::cos(ang);
        const float s = std::sin(ang);
        rt->DrawLine(
            D2D1::Point2F(cx, cy),
            D2D1::Point2F(cx + c * r, cy + s * r),
            brush,
            sw,
            stroke
        );
        const float bx = cx + c * branch_pos;
        const float by = cy + s * branch_pos;
        const float a1 = ang + 0.65f;
        const float a2 = ang - 0.65f;
        rt->DrawLine(
            D2D1::Point2F(bx, by),
            D2D1::Point2F(bx + std::cos(a1) * branch_len, by + std::sin(a1) * branch_len),
            brush,
            sw * 0.85f,
            stroke
        );
        rt->DrawLine(
            D2D1::Point2F(bx, by),
            D2D1::Point2F(bx + std::cos(a2) * branch_len, by + std::sin(a2) * branch_len),
            brush,
            sw * 0.85f,
            stroke
        );
    }
}

void draw_gear_icon(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* brush,
    ID2D1StrokeStyle* stroke,
    float cx,
    float cy,
    float r,
    D2D1_COLOR_F color
) {
    if (!brush) {
        return;
    }
    brush->SetColor(color);
    const float inner_r = r * 0.42f;
    const float mid_r = r * 0.72f;
    const float outer_r = r * 1.02f;
    const float sw = std::max(1.35f, r * 0.22f);

    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), inner_r, inner_r), brush, sw);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), mid_r, mid_r), brush, sw * 0.85f);
    for (int i = 0; i < 8; ++i) {
        const float ang = static_cast<float>(i) * (std::numbers::pi_v<float> * 0.25f);
        const float c = std::cos(ang);
        const float s = std::sin(ang);
        rt->DrawLine(
            D2D1::Point2F(cx + c * mid_r, cy + s * mid_r),
            D2D1::Point2F(cx + c * outer_r, cy + s * outer_r),
            brush,
            sw,
            stroke
        );
    }
}

void draw_clean_icon(
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* brush,
    ID2D1StrokeStyle* stroke,
    float cx,
    float cy,
    float s,
    bool deep,
    D2D1_COLOR_F color
) {
    if (!brush) {
        return;
    }
    brush->SetColor(color);
    const float sw = std::max(1.4f, s * 0.11f);
    const float h = s * 0.5f;

    if (!deep) {
        rt->DrawLine(
            D2D1::Point2F(cx + h * 0.75f, cy - h * 0.75f),
            D2D1::Point2F(cx - h * 0.10f, cy + h * 0.10f),
            brush,
            sw,
            stroke
        );
        rt->DrawLine(
            D2D1::Point2F(cx - h * 0.35f, cy - h * 0.15f),
            D2D1::Point2F(cx + h * 0.15f, cy + h * 0.35f),
            brush,
            sw,
            stroke
        );
        rt->DrawLine(
            D2D1::Point2F(cx - h * 0.35f, cy - h * 0.15f),
            D2D1::Point2F(cx - h * 0.75f, cy + h * 0.35f),
            brush,
            sw,
            stroke
        );
        rt->DrawLine(
            D2D1::Point2F(cx + h * 0.15f, cy + h * 0.35f),
            D2D1::Point2F(cx - h * 0.35f, cy + h * 0.75f),
            brush,
            sw,
            stroke
        );
        rt->DrawLine(
            D2D1::Point2F(cx - h * 0.75f, cy + h * 0.35f),
            D2D1::Point2F(cx - h * 0.35f, cy + h * 0.75f),
            brush,
            sw,
            stroke
        );
    } else {
        rt->DrawLine(
            D2D1::Point2F(cx, cy - h * 0.78f),
            D2D1::Point2F(cx, cy - h * 0.12f),
            brush,
            sw,
            stroke
        );
        const D2D1_RECT_F head = D2D1::RectF(
            cx - h * 0.62f,
            cy - h * 0.12f,
            cx + h * 0.62f,
            cy + h * 0.72f
        );
        rt->DrawRoundedRectangle(D2D1::RoundedRect(head, s * 0.12f, s * 0.12f), brush, sw);
        rt->DrawLine(
            D2D1::Point2F(cx - h * 0.22f, cy + h * 0.24f),
            D2D1::Point2F(cx - h * 0.22f, cy + h * 0.70f),
            brush,
            sw * 0.9f,
            stroke
        );
        rt->DrawLine(
            D2D1::Point2F(cx + h * 0.22f, cy + h * 0.24f),
            D2D1::Point2F(cx + h * 0.22f, cy + h * 0.70f),
            brush,
            sw * 0.9f,
            stroke
        );
    }
}

template <typename T>
void drain_posted_payloads(HWND hwnd, UINT msg_id) noexcept {
    MSG pending{};
    while (PeekMessageW(&pending, hwnd, msg_id, msg_id, PM_REMOVE)) {
        delete reinterpret_cast<T*>(pending.lParam);
    }
}

}  // namespace

MainWindow::MainWindow(MemoryEngine& engine, AppConfig& config, std::wstring ini_path)
    : engine_(engine),
      config_(config),
      ini_path_(std::move(ini_path)),
      accent_color_(rgba(74, 198, 214, 1.0f)),
      accent_hover_color_(rgba(102, 214, 228, 1.0f)) {
    QueryPerformanceFrequency(&qpc_freq_);
    QueryPerformanceCounter(&last_anim_qpc_);
    items_.reserve(32);
    init_snowflakes();
    const bool elevated = engine_.is_elevated() && engine_.has_profile_priv();
    cached_meta_badge_ = std::format(L"{} • v{}", elevated ? L"Admin" : L"Limited", kAppVersionW);
    cached_about_version_ = std::format(L"Version {}  •  Lightweight Windows Memory Cleaner", kAppVersionW);
    refresh_cached_strings();
    status_line_ = make_ready_status();
}

MainWindow::~MainWindow() {
    if (clean_thread_.joinable()) {
        clean_thread_.join();
    }
    release_backbuffer();
}

int MainWindow::sx(int logical_px) const noexcept {
    return MulDiv(logical_px, static_cast<int>(dpi_), 96);
}

void MainWindow::ensure_backbuffer(HDC ref_dc, int w, int h) {
    if (back_dc_ && back_bmp_ && back_bits_ && back_w_ == w && back_h_ == h) {
        return;
    }
    release_backbuffer();

    back_dc_ = CreateCompatibleDC(ref_dc);
    if (!back_dc_) {
        return;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    back_bmp_ = CreateDIBSection(ref_dc, &bmi, DIB_RGB_COLORS, &back_bits_, nullptr, 0);
    if (!back_bmp_ || !back_bits_) {
        release_backbuffer();
        return;
    }

    std::memset(back_bits_, 0, static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
    back_old_bmp_ = SelectObject(back_dc_, back_bmp_);
    back_w_ = w;
    back_h_ = h;
}

void MainWindow::release_backbuffer() noexcept {
    if (back_dc_) {
        if (back_old_bmp_) {
            SelectObject(back_dc_, back_old_bmp_);
            back_old_bmp_ = nullptr;
        }
        DeleteDC(back_dc_);
        back_dc_ = nullptr;
    }
    if (back_bmp_) {
        DeleteObject(back_bmp_);
        back_bmp_ = nullptr;
    }
    back_bits_ = nullptr;
    back_w_ = 0;
    back_h_ = 0;
}

void MainWindow::reset_device_resources() noexcept {
    bg_grad_.Reset();
    bg_grad_w_ = 0;
    bg_grad_h_ = 0;
    bar_geom_.Reset();
    clip_layer_.Reset();
    solid_brush_.Reset();
    dc_rt_.Reset();
}

IDWriteTextFormat* MainWindow::get_text_format(
    float font_px,
    DWRITE_FONT_WEIGHT weight,
    DWRITE_TEXT_ALIGNMENT h_align,
    DWRITE_PARAGRAPH_ALIGNMENT v_align,
    bool wrap
) {
    if (!dwrite_factory_) {
        return nullptr;
    }
    const TextFormatKey key{
        static_cast<int>(std::lround(font_px * 10.0f)),
        static_cast<int>(weight),
        static_cast<int>(h_align),
        static_cast<int>(v_align),
        wrap
    };
    if (const auto it = text_formats_.find(key); it != text_formats_.end()) {
        return it->second.Get();
    }

    ComPtr<IDWriteTextFormat> fmt;
    if (FAILED(dwrite_factory_->CreateTextFormat(
            ui_font_family_.c_str(),
            nullptr,
            weight,
            DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL,
            font_px,
            L"en-us",
            &fmt
        ))) {
        return nullptr;
    }

    fmt->SetTextAlignment(h_align);
    fmt->SetParagraphAlignment(v_align);
    fmt->SetWordWrapping(wrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);

    if (!wrap) {
        ComPtr<IDWriteInlineObject> trim_sign;
        if (SUCCEEDED(dwrite_factory_->CreateEllipsisTrimmingSign(fmt.Get(), &trim_sign))) {
            const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            fmt->SetTrimming(&trimming, trim_sign.Get());
        }
    }

    IDWriteTextFormat* raw = fmt.Get();
    text_formats_.emplace(key, std::move(fmt));
    return raw;
}

float MainWindow::measure_text_width(
    std::wstring_view text,
    float font_px,
    DWRITE_FONT_WEIGHT weight
) {
    if (!dwrite_factory_ || text.empty()) {
        return 0.0f;
    }
    const int px_tenths = static_cast<int>(std::lround(font_px * 10.0f));
    const int w_int = static_cast<int>(weight);
    const TextWidthKeyView lookup{px_tenths, w_int, text};
    if (const auto it = text_width_cache_.find(lookup); it != text_width_cache_.end()) {
        return it->second;
    }

    IDWriteTextFormat* fmt = get_text_format(
        font_px,
        weight,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
        false
    );
    if (!fmt) {
        return 0.0f;
    }
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_factory_->CreateTextLayout(
            text.data(),
            static_cast<UINT32>(text.size()),
            fmt,
            1000.0f,
            100.0f,
            &layout
        ))) {
        return 0.0f;
    }
    DWRITE_TEXT_METRICS metrics{};
    if (FAILED(layout->GetMetrics(&metrics))) {
        return 0.0f;
    }
    if (text_width_cache_.size() >= kMaxTextWidthCache) {
        text_width_cache_.clear();
    }
    text_width_cache_.emplace(TextWidthKey{px_tenths, w_int, std::wstring(text)}, metrics.widthIncludingTrailingWhitespace);
    return metrics.widthIncludingTrailingWhitespace;
}

void MainWindow::draw_text(
    ID2D1RenderTarget* rt,
    std::wstring_view text,
    float font_px,
    DWRITE_FONT_WEIGHT weight,
    D2D1_RECT_F rect,
    D2D1_COLOR_F color,
    DWRITE_TEXT_ALIGNMENT h_align,
    DWRITE_PARAGRAPH_ALIGNMENT v_align,
    bool wrap
) {
    if (!solid_brush_ || text.empty()) {
        return;
    }
    IDWriteTextFormat* fmt = get_text_format(font_px, weight, h_align, v_align, wrap);
    if (!fmt) {
        return;
    }
    solid_brush_->SetColor(color);
    rt->DrawTextW(
        text.data(),
        static_cast<UINT32>(text.size()),
        fmt,
        rect,
        solid_brush_.Get(),
        D2D1_DRAW_TEXT_OPTIONS_CLIP
    );
}

void MainWindow::fill_box(
    ID2D1RenderTarget* rt,
    D2D1_RECT_F rect,
    float radius,
    D2D1_COLOR_F fill,
    D2D1_COLOR_F border,
    float border_w
) {
    if (!solid_brush_) {
        return;
    }
    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    if (fill.a > 0.0f) {
        solid_brush_->SetColor(fill);
        rt->FillRoundedRectangle(rr, solid_brush_.Get());
    }
    if (border.a > 0.0f && border_w > 0.0f) {
        solid_brush_->SetColor(border);
        const D2D1_RECT_F inset = D2D1::RectF(
            rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f
        );
        const float ir = std::max(0.0f, radius - 0.5f);
        rt->DrawRoundedRectangle(D2D1::RoundedRect(inset, ir, ir), solid_brush_.Get(), border_w);
    }
}

void MainWindow::draw_divider(ID2D1RenderTarget* rt, float x0, float x1, float y, D2D1_COLOR_F color) {
    if (!solid_brush_) {
        return;
    }
    solid_brush_->SetColor(color);
    const float sy = std::floor(y) + 0.5f;
    rt->DrawLine(D2D1::Point2F(x0, sy), D2D1::Point2F(x1, sy), solid_brush_.Get(), 1.0f);
}

void MainWindow::refresh_accent_color() noexcept {
    if (config_.snow_theme) {
        accent_color_ = rgba(116, 210, 246, 1.0f);
        accent_hover_color_ = rgba(148, 226, 255, 1.0f);
    } else {
        accent_color_ = rgba(74, 198, 214, 1.0f);
        accent_hover_color_ = rgba(102, 214, 228, 1.0f);
    }

    if (!config_.sync_windows_accent) {
        return;
    }

    DWORD argb = 0;
    BOOL opaque = FALSE;
    if (SUCCEEDED(DwmGetColorizationColor(&argb, &opaque))) {
        float r = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
        float g = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
        float b = static_cast<float>(argb & 0xFFu) / 255.0f;

        const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        if (luma < 0.36f) {
            const float boost = (0.36f - luma) * 1.15f;
            r = std::min(1.0f, r + boost);
            g = std::min(1.0f, g + boost);
            b = std::min(1.0f, b + boost);
        }

        accent_color_ = D2D1::ColorF(r, g, b, 1.0f);
        accent_hover_color_ = D2D1::ColorF(
            std::min(1.0f, r + 0.12f),
            std::min(1.0f, g + 0.12f),
            std::min(1.0f, b + 0.12f),
            1.0f
        );
    }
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
    return d2d_factory_ != nullptr && dwrite_factory_ != nullptr && dc_rt_ != nullptr && solid_brush_ != nullptr;
}

void MainWindow::ensure_render_target() {
    if ((dc_rt_ && solid_brush_) || !d2d_factory_ || !dwrite_factory_) {
        return;
    }
    if (dc_rt_ && !solid_brush_) {
        reset_device_resources();
    }

    const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f,
        D2D1_RENDER_TARGET_USAGE_NONE,
        D2D1_FEATURE_LEVEL_DEFAULT
    );

    HRESULT hr = d2d_factory_->CreateDCRenderTarget(&props, &dc_rt_);
    if (FAILED(hr)) {
        const D2D1_RENDER_TARGET_PROPERTIES sw_props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f,
            96.0f,
            D2D1_RENDER_TARGET_USAGE_NONE,
            D2D1_FEATURE_LEVEL_DEFAULT
        );
        hr = d2d_factory_->CreateDCRenderTarget(&sw_props, &dc_rt_);
    }

    if (SUCCEEDED(hr) && dc_rt_) {
        dc_rt_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        dc_rt_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
        if (FAILED(dc_rt_->CreateSolidColorBrush(rgba(255, 255, 255, 1.0f), &solid_brush_))) {
            reset_device_resources();
            return;
        }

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

void MainWindow::update_window_region(int w, int h) {
    if (!hwnd_ || w <= 0 || h <= 0) {
        return;
    }
    if (dwm_rounded_) {
        SetWindowRgn(hwnd_, nullptr, TRUE);
        return;
    }
    const int d = sx(28);
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, d, d);
    if (rgn) {
        if (!SetWindowRgn(hwnd_, rgn, TRUE)) {
            DeleteObject(rgn);
        }
    }
}

void MainWindow::clamp_window_to_monitor() {
    if (!hwnd_ || IsIconic(hwnd_)) {
        return;
    }
    RECT wr{};
    if (!GetWindowRect(hwnd_, &wr)) {
        return;
    }
    HMONITOR mon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        return;
    }
    const RECT& work = mi.rcWork;
    const int win_w = wr.right - wr.left;
    const int win_h = wr.bottom - wr.top;
    const int max_x = std::max<int>(work.left, work.right - win_w);
    const int max_y = std::max<int>(work.top, work.bottom - win_h);
    const int nx = std::clamp<int>(wr.left, work.left, max_x);
    const int ny = std::clamp<int>(wr.top, work.top, max_y);
    if (nx != wr.left || ny != wr.top) {
        SetWindowPos(hwnd_, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

bool MainWindow::create(HINSTANCE instance, bool start_minimized) {
    if (!init_d2d()) {
        return false;
    }

    refresh_accent_color();
    startup_enabled_ = is_startup_task_enabled();

    HICON big_icon = static_cast<HICON>(LoadImageW(
        instance,
        MAKEINTRESOURCEW(IDI_APP_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXICON),
        GetSystemMetrics(SM_CYICON),
        LR_DEFAULTCOLOR | LR_SHARED
    ));
    HICON small_icon = static_cast<HICON>(LoadImageW(
        instance,
        MAKEINTRESOURCEW(IDI_APP_ICON),
        IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON),
        GetSystemMetrics(SM_CYSMICON),
        LR_DEFAULTCOLOR | LR_SHARED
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
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const int work_w = work.right - work.left;
    const int work_h = work.bottom - work.top;
    const int pos_x = work.left + std::max<int>(0, (work_w - init_w) / 2);
    const int pos_y = work.top + std::max<int>(0, (work_h - init_h) / 2);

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
    const int cx = work.left + std::max<int>(0, (work_w - scaled_w) / 2);
    const int cy = work.top + std::max<int>(0, (work_h - scaled_h) / 2);
    SetWindowPos(hwnd_, nullptr, cx, cy, scaled_w, scaled_h, SWP_NOZORDER | SWP_FRAMECHANGED);
    update_window_region(scaled_w, scaled_h);

    if (!start_minimized) {
        refresh_top_processes();
    }
    refresh_cached_strings();
    rebuild_layout();
    sync_animation_targets(true);

    if (!start_minimized) {
        set_eco_qos(false);
        update_refresh_timer(false, true);
        ShowWindow(hwnd_, SW_SHOW);
        UpdateWindow(hwnd_);
        if (config_.snow_theme && !fullscreen_active_) {
            ensure_anim_timer(snow_interval_ms());
        }
    } else {
        reset_device_resources();
        release_backbuffer();
        text_formats_.clear();
        text_width_cache_.clear();
        update_refresh_timer(true, true);
        set_eco_qos(true);
        trim_self_working_set();
    }
    return true;
}

void MainWindow::apply_dark_mica_chrome() {
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));

    const DWORD corner = kDwmCornerRound;
    const HRESULT corner_hr =
        DwmSetWindowAttribute(hwnd_, kDwmWindowCornerPreference, &corner, sizeof(corner));
    dwm_rounded_ = SUCCEEDED(corner_hr);

    update_dwm_border_color();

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

void MainWindow::update_dwm_border_color() noexcept {
    if (!hwnd_) {
        return;
    }
    const COLORREF border = config_.snow_theme ? RGB(72, 114, 148) : RGB(56, 64, 80);
    DwmSetWindowAttribute(hwnd_, kDwmBorderColor, &border, sizeof(border));
}

D2D1_COLOR_F MainWindow::target_state_color() const noexcept {
    const uint32_t crit_thresh = std::clamp<uint32_t>(config_.auto_ram_percent_threshold, 50, 99);
    const uint32_t warn_thresh = (crit_thresh > 15) ? (crit_thresh - 15) : 35;
    if (snap_.memory_load_percent >= crit_thresh) {
        return rgba(232, 78, 84, 1.0f);
    }
    if (snap_.memory_load_percent >= warn_thresh) {
        return rgba(235, 178, 72, 1.0f);
    }
    return accent_color_;
}

void MainWindow::compute_memory_ratios(float& active_out, float& mod_out, float& standby_out) const noexcept {
    active_out = 0.0f;
    mod_out = 0.0f;
    standby_out = 0.0f;
    if (snap_.total_phys_bytes > 0) {
        const double inv = 1.0 / static_cast<double>(snap_.total_phys_bytes);
        active_out = static_cast<float>(std::clamp(static_cast<double>(snap_.active_bytes) * inv, 0.0, 1.0));
        mod_out = static_cast<float>(std::clamp(static_cast<double>(snap_.modified_bytes) * inv, 0.0, 1.0));
        standby_out = static_cast<float>(std::clamp(static_cast<double>(snap_.standby_bytes) * inv, 0.0, 1.0));
    }
}

void MainWindow::init_snowflakes() noexcept {
    uint32_t seed = 0x5A17C0DEu;
    auto next_unit = [&]() noexcept -> float {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>((seed >> 8) & 0x00FFFFFFu) / 16777215.0f;
    };
    for (size_t i = 0; i < kSnowflakeCount; ++i) {
        Snowflake& f = snowflakes_[i];
        f.x = next_unit();
        f.y = next_unit();
        f.radius = 1.15f + next_unit() * 1.45f;
        f.speed_y = 0.045f + next_unit() * 0.070f;
        f.drift_amp = 0.006f + next_unit() * 0.016f;
        f.drift_phase = next_unit() * (std::numbers::pi_v<float> * 2.0f);
        f.drift_freq = 0.7f + next_unit() * 1.1f;
        f.alpha = 0.16f + next_unit() * 0.36f;
    }
}

void MainWindow::step_snowflakes(float dt) noexcept {
    constexpr float kTwoPi = std::numbers::pi_v<float> * 2.0f;
    for (Snowflake& f : snowflakes_) {
        f.y += f.speed_y * dt;
        f.drift_phase += f.drift_freq * dt;
        if (f.drift_phase > kTwoPi) {
            f.drift_phase -= kTwoPi;
        }
        if (f.y > 1.04f) {
            f.y = -0.04f;
            f.x = std::fmod(f.x + 0.371f, 1.0f);
        }
    }
}

void MainWindow::paint_snow(ID2D1RenderTarget* rt, int w, int h) {
    if (!config_.snow_theme || !solid_brush_ || w <= 0 || h <= 0) {
        return;
    }
    const float fw = rf(w);
    const float fh = rf(h);
    const float dpi_scale = static_cast<float>(dpi_) / 96.0f;
    for (const Snowflake& f : snowflakes_) {
        const float px = (f.x + std::sin(f.drift_phase) * f.drift_amp) * fw;
        const float py = f.y * fh;
        const float pr = f.radius * dpi_scale;
        solid_brush_->SetColor(rgba(224, 242, 255, f.alpha));
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, py), pr, pr), solid_brush_.Get());
    }
}

UINT MainWindow::snow_interval_ms() const noexcept {
    return window_focused_ ? kSnowIntervalMs : kSnowUnfocusedIntervalMs;
}

void MainWindow::refresh_cached_strings() {
    const uint64_t used_phys =
        (snap_.total_phys_bytes >= snap_.avail_phys_bytes)
            ? (snap_.total_phys_bytes - snap_.avail_phys_bytes)
            : 0;
    cached_used_total_ = std::format(
        L"{} of {} Total",
        MemoryEngine::format_bytes(used_phys),
        MemoryEngine::format_bytes(snap_.total_phys_bytes)
    );
    cached_avail_ = std::format(L"{} available", MemoryEngine::format_bytes(snap_.avail_phys_bytes));
    cached_active_ = MemoryEngine::format_bytes(snap_.active_bytes);
    cached_standby_ = MemoryEngine::format_bytes(snap_.standby_bytes);
    cached_free_ = MemoryEngine::format_bytes(snap_.free_zero_bytes);
    cached_reclaimed_ = std::format(
        L"Total Reclaimed: {}",
        MemoryEngine::format_bytes(config_.lifetime_reclaimed_bytes)
    );
    const size_t proc_count = std::min(top_processes_.size(), kMaxTopProcesses);
    for (size_t i = 0; i < proc_count; ++i) {
        cached_proc_mem_[i] = MemoryEngine::format_bytes(top_processes_[i].working_set_bytes);
    }
    cached_step_ram_ = std::format(L"{}%", config_.auto_ram_percent_threshold);
    cached_step_standby_ = std::format(L"{} MB", config_.auto_standby_mb_threshold);
    cached_step_free_ = std::format(L"{} MB", config_.auto_free_mb_floor);
    cached_step_cooldown_ = std::format(L"{} s", config_.auto_cooldown_seconds);
}

void MainWindow::sync_animation_targets(bool snap_immediately) {
    const float target_load = static_cast<float>(std::min<uint32_t>(snap_.memory_load_percent, 100));
    float target_active = 0.0f;
    float target_mod = 0.0f;
    float target_standby = 0.0f;
    compute_memory_ratios(target_active, target_mod, target_standby);
    const D2D1_COLOR_F target_col = target_state_color();

    if (snap_immediately || !anim_initialized_) {
        anim_load_percent_ = target_load;
        anim_active_ratio_ = target_active;
        anim_modified_ratio_ = target_mod;
        anim_standby_ratio_ = target_standby;
        anim_state_col_ = target_col;
        clean_flash_ = 0.0f;
        clean_pulse_phase_ = 0.0f;
        trim_flash_pid_ = 0;
        trim_flash_alpha_ = 0.0f;
        hover_anim_.fill(0.0f);
        press_anim_.fill(0.0f);
        for (const auto& item : items_) {
            const size_t idx = ctrl_idx(item.id);
            if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Checkbox) {
                toggle_anim_[idx] = item.checked ? 1.0f : 0.0f;
            }
            hover_anim_[idx] = (item.id == hovered_id_) ? 1.0f : 0.0f;
            press_anim_[idx] = (item.id == pressed_id_) ? 1.0f : 0.0f;
        }
        anim_initialized_ = true;
        return;
    }

    ensure_anim_timer();
}

bool MainWindow::is_ui_active() const noexcept {
    return hwnd_ != nullptr && IsWindowVisible(hwnd_) != FALSE && IsIconic(hwnd_) == FALSE;
}

bool MainWindow::is_control_enabled(ControlId id) const noexcept {
    if (clean_busy_ && (id == ControlId::BtnSafeClean || id == ControlId::BtnDeepClean)) {
        return false;
    }
    if (update_busy_ && id == ControlId::BtnUpdate) {
        return false;
    }
    return id != ControlId::None;
}

void MainWindow::set_eco_qos(bool enable) noexcept {
    if (eco_qos_enabled_ == enable) {
        return;
    }
    PROCESS_POWER_THROTTLING_STATE pts{};
    pts.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
    pts.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
    pts.StateMask = enable ? PROCESS_POWER_THROTTLING_EXECUTION_SPEED : 0;
    if (SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pts, sizeof(pts))) {
        eco_qos_enabled_ = enable;
    }
}

void MainWindow::update_refresh_timer(bool background, bool force) noexcept {
    if (!hwnd_) {
        return;
    }
    if (!force && refresh_timer_bg_ == background) {
        return;
    }
    refresh_timer_bg_ = background;
    if (background) {
        SetCoalescableTimer(hwnd_, kTimerRefreshId, kRefreshBgMs, nullptr, kRefreshBgTolMs);
    } else {
        SetCoalescableTimer(hwnd_, kTimerRefreshId, kRefreshFgMs, nullptr, kRefreshFgTolMs);
    }
}

bool MainWindow::is_stepper_id(ControlId id) noexcept {
    switch (id) {
        case ControlId::BtnStepRamMinus:
        case ControlId::BtnStepRamPlus:
        case ControlId::BtnStepStandbyMinus:
        case ControlId::BtnStepStandbyPlus:
        case ControlId::BtnStepFreeMinus:
        case ControlId::BtnStepFreePlus:
        case ControlId::BtnStepCooldownMinus:
        case ControlId::BtnStepCooldownPlus:
            return true;
        default:
            return false;
    }
}

void MainWindow::stop_stepper_repeat(bool flush_config) noexcept {
    if (hwnd_ && stepper_repeat_active_) {
        KillTimer(hwnd_, kTimerRepeatId);
    }
    stepper_repeat_active_ = false;
    stepper_repeat_fast_ = false;
    if (flush_config && stepper_config_dirty_) {
        stepper_config_dirty_ = false;
        save_config(ini_path_, config_);
    } else if (!flush_config) {
        stepper_config_dirty_ = false;
    }
}

std::wstring_view MainWindow::tooltip_for_control(ControlId id) const noexcept {
    switch (id) {
        case ControlId::BtnLogoAbout:
            return L"About RamBai";
        case ControlId::BtnSnowToggle:
            return config_.snow_theme ? L"Snow Theme: On" : L"Snow Theme: Off";
        case ControlId::BtnSettingsToggle:
            return (view_ == ViewMode::Settings) ? L"Back to Dashboard" : L"Settings (Ctrl+,)";
        case ControlId::BtnMinimize:
            return L"Minimize";
        case ControlId::BtnClose:
            return config_.minimize_on_close ? L"Hide to Tray" : L"Close";
        default:
            return {};
    }
}

void MainWindow::stop_tooltip_timer() noexcept {
    if (hwnd_ && tooltip_timer_active_) {
        KillTimer(hwnd_, kTimerTooltipId);
    }
    tooltip_timer_active_ = false;
}

void MainWindow::clear_pointer_state() noexcept {
    stop_stepper_repeat(true);
    stop_tooltip_timer();
    tooltip_visible_ = false;
    tooltip_id_ = ControlId::None;
    tooltip_text_ = {};
    if (hwnd_ && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    hovered_id_ = ControlId::None;
    pressed_id_ = ControlId::None;
    mouse_tracked_ = false;
    hover_anim_.fill(0.0f);
    press_anim_.fill(0.0f);
}

void MainWindow::hide_to_tray() {
    clear_pointer_state();
    if (capturing_hotkey_) {
        capturing_hotkey_ = false;
        status_is_alert_ = false;
        status_line_ = make_ready_status();
    }
    stop_anim_timer();
    if (hwnd_) {
        ShowWindow(hwnd_, SW_HIDE);
    }
    reset_device_resources();
    release_backbuffer();
    text_formats_.clear();
    text_width_cache_.clear();
    update_refresh_timer(true);
    if (!clean_busy_) {
        set_eco_qos(true);
    }
    trim_self_working_set();
}

void MainWindow::show_from_tray() {
    if (!hwnd_) {
        return;
    }
    was_minimized_ = false;
    set_eco_qos(false);
    update_refresh_timer(false);
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    clamp_window_to_monitor();
    SetForegroundWindow(hwnd_);

    fullscreen_active_ = config_.snow_theme && MemoryEngine::is_fullscreen_app_active();
    snap_ = engine_.query_snapshot();
    update_tray_if_changed();
    if (view_ == ViewMode::Dashboard) {
        refresh_top_processes();
    }
    refresh_cached_strings();
    rebuild_layout();
    sync_animation_targets(true);
    if (clean_busy_) {
        ensure_anim_timer(kAnimIntervalMs);
    } else if (config_.snow_theme && !fullscreen_active_) {
        ensure_anim_timer(snow_interval_ms());
    }
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::ensure_anim_timer(UINT interval_ms) {
    if (!is_ui_active()) {
        return;
    }
    if (anim_timer_active_ && anim_timer_interval_ == interval_ms) {
        return;
    }
    if (!anim_timer_active_) {
        QueryPerformanceCounter(&last_anim_qpc_);
    }
    SetTimer(hwnd_, kTimerAnimId, interval_ms, nullptr);
    anim_timer_active_ = true;
    anim_timer_interval_ = interval_ms;
}

void MainWindow::stop_anim_timer() noexcept {
    if (hwnd_ && anim_timer_active_) {
        KillTimer(hwnd_, kTimerAnimId);
    }
    anim_timer_active_ = false;
    anim_timer_interval_ = 0;
}

void MainWindow::step_animations() {
    if (!is_ui_active()) {
        stop_anim_timer();
        return;
    }

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    float dt = 1.0f / 60.0f;
    if (qpc_freq_.QuadPart > 0) {
        dt = static_cast<float>(now.QuadPart - last_anim_qpc_.QuadPart) /
             static_cast<float>(qpc_freq_.QuadPart);
    }
    last_anim_qpc_ = now;
    dt = std::clamp(dt, 0.001f, 0.05f);

    bool any_active = false;

    const float target_load = static_cast<float>(std::min<uint32_t>(snap_.memory_load_percent, 100));
    float target_active = 0.0f;
    float target_mod = 0.0f;
    float target_standby = 0.0f;
    compute_memory_ratios(target_active, target_mod, target_standby);
    const D2D1_COLOR_F target_col = target_state_color();

    any_active |= damp_towards(anim_load_percent_, target_load, 8.5f, dt, 0.05f);
    any_active |= damp_towards(anim_active_ratio_, target_active, 9.0f, dt, 0.0005f);
    any_active |= damp_towards(anim_modified_ratio_, target_mod, 9.0f, dt, 0.0005f);
    any_active |= damp_towards(anim_standby_ratio_, target_standby, 9.0f, dt, 0.0005f);
    any_active |= damp_towards(clean_flash_, 0.0f, 5.5f, dt, 0.005f);
    any_active |= damp_towards(trim_flash_alpha_, 0.0f, 6.5f, dt, 0.005f);
    if (trim_flash_alpha_ == 0.0f) {
        trim_flash_pid_ = 0;
    }
    if (clean_busy_) {
        clean_pulse_phase_ += dt * 4.5f;
        if (clean_pulse_phase_ > std::numbers::pi_v<float> * 2.0f) {
            clean_pulse_phase_ -= std::numbers::pi_v<float> * 2.0f;
        }
        any_active = true;
    } else if (clean_pulse_phase_ != 0.0f) {
        clean_pulse_phase_ = 0.0f;
    }
    any_active |= damp_towards(anim_state_col_.r, target_col.r, 8.0f, dt, 0.003f);
    any_active |= damp_towards(anim_state_col_.g, target_col.g, 8.0f, dt, 0.003f);
    any_active |= damp_towards(anim_state_col_.b, target_col.b, 8.0f, dt, 0.003f);
    anim_state_col_.a = 1.0f;

    for (const auto& item : items_) {
        const size_t idx = ctrl_idx(item.id);
        const bool enabled = is_control_enabled(item.id);
        const float hover_target = (enabled && item.id == hovered_id_) ? 1.0f : 0.0f;
        const float press_target = (enabled && item.id == pressed_id_) ? 1.0f : 0.0f;

        any_active |= damp_towards(hover_anim_[idx], hover_target, 22.0f, dt, 0.005f);
        any_active |= damp_towards(press_anim_[idx], press_target, 30.0f, dt, 0.005f);

        if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Checkbox) {
            const float t_target = item.checked ? 1.0f : 0.0f;
            any_active |= damp_towards(toggle_anim_[idx], t_target, 20.0f, dt, 0.005f);
        }
    }

    const bool snow_running = config_.snow_theme && !fullscreen_active_;
    if (snow_running) {
        step_snowflakes(dt);
    }

    InvalidateRect(hwnd_, nullptr, FALSE);
    if (any_active) {
        ensure_anim_timer(kAnimIntervalMs);
    } else if (snow_running) {
        ensure_anim_timer(snow_interval_ms());
    } else {
        stop_anim_timer();
    }
}

void MainWindow::switch_view(ViewMode next_view) {
    clear_pointer_state();
    if (capturing_hotkey_) {
        capturing_hotkey_ = false;
        status_is_alert_ = false;
        status_line_ = make_ready_status();
    }
    view_ = next_view;
    if (view_ == ViewMode::Dashboard) {
        refresh_top_processes();
    } else if (view_ == ViewMode::Settings) {
        startup_enabled_ = is_startup_task_enabled();
    }
    refresh_cached_strings();
    rebuild_layout();
    for (const auto& item : items_) {
        if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Checkbox) {
            toggle_anim_[ctrl_idx(item.id)] = item.checked ? 1.0f : 0.0f;
        }
    }
    if (is_ui_active()) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::rebuild_layout() {
    items_.clear();

    RECT client{};
    const int w = (hwnd_ && GetClientRect(hwnd_, &client) && client.right > client.left)
        ? static_cast<int>(client.right - client.left)
        : sx(kLogicalWidth);
    const int pad = sx(24);
    const int full_w = w - pad * 2;
    const int gap = sx(12);
    const int half_w = (full_w - gap) / 2;

    // Header top-right controls: Snow Theme, Settings gear, Minimize, Close.
    const int ctrl_y = sx(14);
    const int ctrl_h = sx(28);
    const int ctrl_w = sx(28);
    const int close_l = w - pad - ctrl_w;
    const int min_l = close_l - sx(6) - ctrl_w;
    const int set_l = min_l - sx(8) - ctrl_w;
    const int snow_l = set_l - sx(6) - ctrl_w;

    const int badge_l = pad + sx(104);
    const int badge_w = std::clamp(
        static_cast<int>(std::ceil(measure_text_width(cached_meta_badge_, pt_px(8.0f), DWRITE_FONT_WEIGHT_SEMI_BOLD))) + sx(18),
        sx(96),
        std::max(sx(96), snow_l - sx(12) - badge_l)
    );
    header_brand_right_ = badge_l + badge_w + sx(6);

    items_.push_back({
        ControlId::BtnLogoAbout,
        {pad - sx(4), sx(12), header_brand_right_, sx(44)},
        L"",
        ItemKind::BrandLogo,
        false,
        false,
        view_ == ViewMode::About,
        ButtonIcon::None
    });

    items_.push_back({
        ControlId::BtnSnowToggle,
        {snow_l, ctrl_y, snow_l + ctrl_w, ctrl_y + ctrl_h},
        L"",
        ItemKind::WindowControl,
        config_.snow_theme,
        false,
        config_.snow_theme,
        ButtonIcon::Snowflake
    });
    items_.push_back({
        ControlId::BtnSettingsToggle,
        {set_l, ctrl_y, set_l + ctrl_w, ctrl_y + ctrl_h},
        L"",
        ItemKind::WindowControl,
        view_ == ViewMode::Settings,
        false,
        view_ == ViewMode::Settings,
        ButtonIcon::SettingsGear
    });
    items_.push_back({
        ControlId::BtnMinimize,
        {min_l, ctrl_y, min_l + ctrl_w, ctrl_y + ctrl_h},
        L"",
        ItemKind::WindowControl,
        false,
        false,
        false,
        ButtonIcon::None
    });
    items_.push_back({
        ControlId::BtnClose,
        {close_l, ctrl_y, close_l + ctrl_w, ctrl_y + ctrl_h},
        L"",
        ItemKind::WindowControl,
        false,
        true,
        false,
        ButtonIcon::None
    });

    if (view_ == ViewMode::About) {
        const int foot_btn_y = sx(458);
        const int foot_btn_h = sx(38);
        items_.push_back({
            ControlId::BtnOpenGitHub,
            {pad, foot_btn_y, pad + half_w, foot_btn_y + foot_btn_h},
            L"Open GitHub",
            ItemKind::Button,
            false,
            false,
            false,
            ButtonIcon::None
        });
        items_.push_back({
            ControlId::BtnBackDashboard,
            {pad + half_w + gap, foot_btn_y, pad + full_w, foot_btn_y + foot_btn_h},
            L"Back",
            ItemKind::Button,
            true,
            false,
            false,
            ButtonIcon::None
        });
        return;
    }

    if (view_ == ViewMode::Settings) {
        const int col_gap = sx(14);
        const int col_w = (full_w - col_gap) / 2;

        const int tog_h = sx(22);
        auto add_tog = [&](ControlId id, int col, int y, const wchar_t* label, bool checked) {
            const int x = pad + col * (col_w + col_gap);
            items_.push_back({id, {x, y, x + col_w, y + tog_h}, label, ItemKind::Toggle, false, false, checked, ButtonIcon::None});
        };

        add_tog(ControlId::ChkAutoClean, 0, sx(88), L"Smart Auto-Clean", config_.auto_clean_enabled);
        add_tog(ControlId::ChkPauseFullscreen, 1, sx(88), L"Pause in Fullscreen", config_.pause_in_fullscreen);
        add_tog(ControlId::ChkAutoSafeOnly, 0, sx(114), L"Auto-Clean Safe Only", config_.auto_clean_safe_only);
        add_tog(ControlId::ChkLowPrioStandby, 1, sx(114), L"Low-Priority Standby", config_.deep_clean.low_priority_standby_only);

        const int step_w = sx(22);
        const int step_h = sx(22);
        const int val_w = sx(62);
        auto add_stepper = [&](int col, int y, ControlId minus_id, ControlId plus_id) {
            const int col_r = pad + col * (col_w + col_gap) + col_w;
            items_.push_back({
                minus_id,
                {col_r - step_w * 2 - val_w, y, col_r - step_w - val_w, y + step_h},
                L"-",
                ItemKind::CompactButton,
                false,
                false,
                false,
                ButtonIcon::None
            });
            items_.push_back({
                plus_id,
                {col_r - step_w, y, col_r, y + step_h},
                L"+",
                ItemKind::CompactButton,
                false,
                false,
                false,
                ButtonIcon::None
            });
        };

        add_stepper(0, sx(146), ControlId::BtnStepRamMinus, ControlId::BtnStepRamPlus);
        add_stepper(1, sx(146), ControlId::BtnStepStandbyMinus, ControlId::BtnStepStandbyPlus);
        add_stepper(0, sx(174), ControlId::BtnStepFreeMinus, ControlId::BtnStepFreePlus);
        add_stepper(1, sx(174), ControlId::BtnStepCooldownMinus, ControlId::BtnStepCooldownPlus);

        const int chk_y0 = sx(227);
        const int chk_h = sx(22);
        const int chk_step = sx(23);
        auto add_chk = [&](ControlId id, int col, int row, const wchar_t* label, bool checked) {
            const int x = pad + col * (col_w + col_gap);
            const int y = chk_y0 + row * chk_step;
            items_.push_back({id, {x, y, x + col_w, y + chk_h}, label, ItemKind::Checkbox, false, false, checked, ButtonIcon::None});
        };

        add_chk(ControlId::ChkWorkingSets, 0, 0, L"Working Sets", config_.deep_clean.working_sets);
        add_chk(ControlId::ChkFileCache, 1, 0, L"System File Cache", config_.deep_clean.system_file_cache);
        add_chk(ControlId::ChkModified, 0, 1, L"Modified Page List", config_.deep_clean.modified_list);
        add_chk(ControlId::ChkStandby, 1, 1, L"Standby Page List", config_.deep_clean.standby_list);
        add_chk(ControlId::ChkCombine, 0, 2, L"Combine Physical Pages", config_.deep_clean.combine_pages);
        add_chk(ControlId::ChkRegistry, 1, 2, L"Registry Cache", config_.deep_clean.registry_cache);

        add_tog(ControlId::ChkRunAtStartup, 0, sx(332), L"Run at Startup", startup_enabled_);
        add_tog(ControlId::ChkStartMinimized, 1, sx(332), L"Start Minimized", config_.start_minimized);
        add_tog(ControlId::ChkMinimizeOnClose, 0, sx(357), L"Hide to Tray on Close", config_.minimize_on_close);
        add_tog(ControlId::ChkAutoProtectForeground, 1, sx(357), L"Protect Active App", config_.deep_clean.auto_protect_foreground);
        add_tog(ControlId::ChkSyncAccent, 0, sx(382), L"Sync Windows Accent", config_.sync_windows_accent);
        add_tog(ControlId::ChkAutoCheckUpdates, 1, sx(382), L"Auto Check Updates", config_.auto_check_updates);

        const int hk_y = sx(414);
        const std::wstring hk_label = capturing_hotkey_
            ? L"Press Key Combo..."
            : format_hotkey(config_.hotkey_modifiers, config_.hotkey_vk);
        items_.push_back({
            ControlId::BtnHotkeyCapture,
            {pad + full_w - sx(184), hk_y, pad + full_w, hk_y + sx(26)},
            hk_label,
            ItemKind::CompactButton,
            capturing_hotkey_,
            false,
            capturing_hotkey_,
            ButtonIcon::None
        });

        const int act_y = sx(458);
        const int act_h = sx(36);
        const int act_gap = sx(10);
        const int upd_w = sx(154);
        const int ini_w = sx(134);
        const int done_w = full_w - upd_w - ini_w - act_gap * 2;

        std::wstring upd_label = L"Check Updates";
        bool upd_primary = false;
        if (update_busy_) {
            upd_label = update_installing_ ? L"Installing..." : L"Checking...";
        } else if (pending_update_.update_available) {
            std::wstring ver = pending_update_.latest_tag;
            if (!ver.empty() && (ver.front() == L'v' || ver.front() == L'V')) {
                ver.erase(ver.begin());
            }
            upd_label = L"Install v" + ver;
            upd_primary = true;
        }

        items_.push_back({
            ControlId::BtnUpdate,
            {pad, act_y, pad + upd_w, act_y + act_h},
            upd_label,
            ItemKind::CompactButton,
            upd_primary,
            false,
            false,
            ButtonIcon::None
        });
        items_.push_back({
            ControlId::BtnOpenIni,
            {pad + upd_w + act_gap, act_y, pad + upd_w + act_gap + ini_w, act_y + act_h},
            L"Open RamBai.ini",
            ItemKind::CompactButton,
            false,
            false,
            false,
            ButtonIcon::None
        });
        items_.push_back({
            ControlId::BtnBackDashboard,
            {pad + full_w - done_w, act_y, pad + full_w, act_y + act_h},
            L"Done",
            ItemKind::CompactButton,
            !upd_primary,
            false,
            false,
            ButtonIcon::None
        });
        return;
    }

    // Dashboard primary actions (Safe Clean & Deep Clean).
    const int btn_y = sx(244);
    const int btn_h = sx(44);
    const bool safe_cleaning = clean_busy_ && (clean_trigger_btn_ == ControlId::BtnSafeClean);
    const bool deep_cleaning = clean_busy_ && (clean_trigger_btn_ == ControlId::BtnDeepClean);
    items_.push_back({
        ControlId::BtnSafeClean,
        {pad, btn_y, pad + half_w, btn_y + btn_h},
        safe_cleaning ? L"Cleaning..." : L"Safe Clean",
        ItemKind::Button,
        true,
        false,
        false,
        ButtonIcon::SafeClean
    });
    items_.push_back({
        ControlId::BtnDeepClean,
        {pad + half_w + gap, btn_y, pad + full_w, btn_y + btn_h},
        deep_cleaning ? L"Cleaning..." : L"Deep Clean",
        ItemKind::Button,
        false,
        false,
        false,
        ButtonIcon::DeepClean
    });

    const ControlId trim_ids[kMaxTopProcesses] = {
        ControlId::BtnProcTrim0,
        ControlId::BtnProcTrim1,
        ControlId::BtnProcTrim2
    };
    const int proc_y0 = sx(348);
    const int proc_step = sx(48);
    const int trim_w = sx(62);
    const int trim_h = sx(28);
    const size_t proc_count = std::min(top_processes_.size(), kMaxTopProcesses);
    last_layout_proc_count_ = proc_count;

    for (size_t i = 0; i < proc_count; ++i) {
        const int py = proc_y0 + static_cast<int>(i) * proc_step;
        items_.push_back({
            trim_ids[i],
            {pad + full_w - trim_w, py, pad + full_w, py + trim_h},
            L"Trim",
            ItemKind::CompactButton,
            false,
            false,
            false,
            ButtonIcon::None
        });
    }

    if (pending_update_.update_available || (update_busy_ && update_installing_)) {
        std::wstring ver = pending_update_.latest_tag;
        if (!ver.empty() && (ver.front() == L'v' || ver.front() == L'V')) {
            ver.erase(ver.begin());
        }
        const std::wstring label = update_installing_ ? L"Installing..." : (L"Install v" + ver);
        const int pill_w = sx(104);
        const int pill_h = sx(24);
        const int pill_y = sx(525);
        items_.push_back({
            ControlId::BtnUpdate,
            {pad + full_w - pill_w, pill_y, pad + full_w, pill_y + pill_h},
            label,
            ItemKind::CompactButton,
            true,
            false,
            false,
            ButtonIcon::None
        });
    }
}

void MainWindow::refresh_top_processes() {
    top_processes_ = engine_.query_top_processes(kMaxTopProcesses);
}

std::wstring MainWindow::make_tray_tooltip() const {
    return std::format(
        L"{} | Load {}% | Active {} | Standby {} | Free {}",
        kAppName,
        snap_.memory_load_percent,
        MemoryEngine::format_bytes(snap_.active_bytes),
        MemoryEngine::format_bytes(snap_.standby_bytes),
        MemoryEngine::format_bytes(snap_.free_zero_bytes)
    );
}

std::wstring MainWindow::make_ready_status() const {
    return std::format(
        L"Ready  •  {}",
        format_hotkey(config_.hotkey_modifiers, config_.hotkey_vk)
    );
}

void MainWindow::update_tray_if_changed(bool force) {
    const std::wstring tooltip = make_tray_tooltip();
    if (!force &&
        snap_.memory_load_percent == last_tray_pct_ &&
        config_.auto_ram_percent_threshold == last_tray_thresh_ &&
        tooltip == last_tray_tooltip_) {
        return;
    }
    last_tray_pct_ = snap_.memory_load_percent;
    last_tray_thresh_ = config_.auto_ram_percent_threshold;
    last_tray_tooltip_ = tooltip;
    tray_.update(snap_.memory_load_percent, config_.auto_ram_percent_threshold, tooltip);
}

void MainWindow::refresh_telemetry() {
    snap_ = engine_.query_snapshot();
    update_tray_if_changed();

    const bool ui_active = is_ui_active();
    const bool need_fs_check =
        (config_.snow_theme && ui_active) ||
        (config_.auto_clean_enabled && config_.pause_in_fullscreen);
    const bool fs_now = need_fs_check ? MemoryEngine::is_fullscreen_app_active() : false;

    if (config_.snow_theme && ui_active) {
        const bool was_fs = fullscreen_active_;
        fullscreen_active_ = fs_now;
        if (was_fs && !fullscreen_active_) {
            ensure_anim_timer(snow_interval_ms());
        }
    } else if (!config_.snow_theme) {
        fullscreen_active_ = false;
    }

    const bool auto_cleaned = evaluate_auto_clean(fs_now);

    if (!auto_cleaned && ui_active) {
        if (view_ == ViewMode::Dashboard) {
            const bool hovering_trim =
                hovered_id_ == ControlId::BtnProcTrim0 ||
                hovered_id_ == ControlId::BtnProcTrim1 ||
                hovered_id_ == ControlId::BtnProcTrim2 ||
                pressed_id_ == ControlId::BtnProcTrim0 ||
                pressed_id_ == ControlId::BtnProcTrim1 ||
                pressed_id_ == ControlId::BtnProcTrim2;
            if (!hovering_trim) {
                refresh_top_processes();
                if (std::min(top_processes_.size(), kMaxTopProcesses) != last_layout_proc_count_) {
                    rebuild_layout();
                }
            }
        }
        refresh_cached_strings();
        sync_animation_targets(false);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

bool MainWindow::evaluate_auto_clean(bool fullscreen_now) {
    if (!config_.auto_clean_enabled || clean_busy_) {
        return false;
    }

    const auto now = std::chrono::steady_clock::now();
    if (has_auto_cleaned_once_) {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::seconds>(now - last_auto_clean_).count();
        if (elapsed < static_cast<int64_t>(config_.auto_cooldown_seconds)) {
            return false;
        }
    }

    if (config_.pause_in_fullscreen && fullscreen_now) {
        return false;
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
            config_.auto_clean_safe_only ? make_safe_options() : config_.deep_clean;
        start_clean_async(opts, hit_standby_bug ? L"Auto Standby Clean" : L"Auto Clean", ControlId::None);
        return true;
    }
    return false;
}

CleanOptions MainWindow::make_safe_options() const noexcept {
    return MemoryEngine::safe_preset(config_.deep_clean.low_priority_standby_only);
}

void MainWindow::start_clean_async(const CleanOptions& opts, std::wstring tag, ControlId trigger_btn) {
    if (clean_busy_) {
        return;
    }
    if (clean_thread_.joinable()) {
        clean_thread_.join();
    }

    set_eco_qos(false);
    clean_busy_ = true;
    clean_trigger_btn_ = trigger_btn;
    clean_pulse_phase_ = 0.0f;
    status_is_alert_ = false;
    status_line_ = tag + L"...";
    rebuild_layout();
    if (is_ui_active()) {
        ensure_anim_timer();
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    auto bridge = update_bridge_;
    MemoryEngine* engine_ptr = &engine_;
    clean_thread_ = std::thread([bridge, engine_ptr, opts, tag = std::move(tag)]() mutable {
        auto* payload = new CleanDonePayload{};
        payload->report = engine_ptr->run_clean(opts);
        payload->snap = engine_ptr->query_snapshot();
        payload->tag = std::move(tag);

        std::lock_guard<std::mutex> lock(bridge->mu);
        if (!bridge->hwnd ||
            !PostMessageW(bridge->hwnd, kMsgCleanDone, 0, reinterpret_cast<LPARAM>(payload))) {
            delete payload;
        }
    });
}

void MainWindow::handle_trim_process(size_t index) {
    if (index >= top_processes_.size()) {
        return;
    }
    const auto target = top_processes_[index];
    int64_t reclaimed = 0;
    if (engine_.trim_process(target.pid, &reclaimed)) {
        const uint64_t gained = (reclaimed > 0) ? static_cast<uint64_t>(reclaimed) : 0ULL;
        config_.lifetime_reclaimed_bytes += gained;
        ++config_.lifetime_clean_count;
        save_config(ini_path_, config_);

        snap_ = engine_.query_snapshot();
        update_tray_if_changed();
        status_is_alert_ = false;
        status_line_ = std::format(
            L"Trimmed {} ({} reclaimed)",
            target.name,
            MemoryEngine::format_bytes(gained)
        );
        trim_flash_pid_ = target.pid;
        trim_flash_alpha_ = 1.0f;
        clean_flash_ = 0.55f;
    } else {
        status_is_alert_ = true;
        status_line_ = std::format(L"Could not trim {}", target.name);
    }

    refresh_top_processes();
    refresh_cached_strings();
    rebuild_layout();
    sync_animation_targets(false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

bool MainWindow::handle_hotkey_capture(WPARAM vk) {
    if (!capturing_hotkey_) {
        return false;
    }

    if (vk == VK_ESCAPE) {
        capturing_hotkey_ = false;
        status_is_alert_ = false;
        status_line_ = L"Shortcut capture canceled.";
        rebuild_layout();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

    if (vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
        vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU ||
        vk == VK_SHIFT || vk == VK_LSHIFT || vk == VK_RSHIFT ||
        vk == VK_LWIN || vk == VK_RWIN) {
        return true;
    }

    uint32_t mods = 0;
    if ((GetKeyState(VK_CONTROL) & 0x8000) != 0) {
        mods |= MOD_CONTROL;
    }
    if ((GetKeyState(VK_MENU) & 0x8000) != 0) {
        mods |= MOD_ALT;
    }
    if ((GetKeyState(VK_SHIFT) & 0x8000) != 0) {
        mods |= MOD_SHIFT;
    }
    if ((GetKeyState(VK_LWIN) & 0x8000) != 0 || (GetKeyState(VK_RWIN) & 0x8000) != 0) {
        mods |= MOD_WIN;
    }

    if (mods == 0) {
        status_is_alert_ = true;
        status_line_ = L"Hold Ctrl, Alt, or Shift with a key.";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

    UnregisterHotKey(hwnd_, kHotkeyId);
    const uint32_t new_vk = static_cast<uint32_t>(vk);
    if (RegisterHotKey(hwnd_, kHotkeyId, mods | MOD_NOREPEAT, new_vk)) {
        config_.hotkey_modifiers = mods;
        config_.hotkey_vk = new_vk;
        save_config(ini_path_, config_);
        capturing_hotkey_ = false;
        status_is_alert_ = false;
        status_line_ = std::format(L"Shortcut: {}", format_hotkey(mods, new_vk));
    } else {
        RegisterHotKey(hwnd_, kHotkeyId, config_.hotkey_modifiers | MOD_NOREPEAT, config_.hotkey_vk);
        capturing_hotkey_ = false;
        status_is_alert_ = true;
        status_line_ = L"Shortcut already in use.";
    }

    rebuild_layout();
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

void MainWindow::start_update_check(bool silent) {
    if (update_busy_) {
        return;
    }
    update_busy_ = true;
    update_installing_ = false;
    update_silent_check_ = silent;
    if (!silent) {
        status_is_alert_ = false;
        status_line_ = L"Checking for updates...";
    }
    rebuild_layout();
    if (is_ui_active()) {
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
    update_installing_ = true;
    status_is_alert_ = false;
    status_line_ = L"Downloading " + pending_update_.latest_tag + L"...";
    rebuild_layout();
    if (is_ui_active()) {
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

void MainWindow::apply_stepper_click(ControlId id) {
    bool changed_ram = false;
    switch (id) {
        case ControlId::BtnStepRamMinus:
            config_.auto_ram_percent_threshold = step_clamp_u32(config_.auto_ram_percent_threshold, -5, 50, 95);
            changed_ram = true;
            break;
        case ControlId::BtnStepRamPlus:
            config_.auto_ram_percent_threshold = step_clamp_u32(config_.auto_ram_percent_threshold, 5, 50, 95);
            changed_ram = true;
            break;
        case ControlId::BtnStepStandbyMinus:
            config_.auto_standby_mb_threshold = step_clamp_u32(config_.auto_standby_mb_threshold, -512, 512, 32768);
            break;
        case ControlId::BtnStepStandbyPlus:
            config_.auto_standby_mb_threshold = step_clamp_u32(config_.auto_standby_mb_threshold, 512, 512, 32768);
            break;
        case ControlId::BtnStepFreeMinus:
            config_.auto_free_mb_floor = step_clamp_u32(config_.auto_free_mb_floor, -256, 256, 16384);
            break;
        case ControlId::BtnStepFreePlus:
            config_.auto_free_mb_floor = step_clamp_u32(config_.auto_free_mb_floor, 256, 256, 16384);
            break;
        case ControlId::BtnStepCooldownMinus:
            config_.auto_cooldown_seconds = step_clamp_u32(config_.auto_cooldown_seconds, -15, 15, 1800);
            break;
        case ControlId::BtnStepCooldownPlus:
            config_.auto_cooldown_seconds = step_clamp_u32(config_.auto_cooldown_seconds, 15, 15, 1800);
            break;
        default:
            return;
    }
    if (changed_ram) {
        update_tray_if_changed();
    }
    refresh_cached_strings();
    sync_animation_targets(false);
    if (is_ui_active()) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::handle_click(ControlId id) {
    if (!is_control_enabled(id)) {
        return;
    }

    bool config_dirty = false;

    switch (id) {
        case ControlId::BtnLogoAbout:
            switch_view(view_ == ViewMode::About ? ViewMode::Dashboard : ViewMode::About);
            return;
        case ControlId::BtnSnowToggle:
            config_.snow_theme = !config_.snow_theme;
            fullscreen_active_ = config_.snow_theme && MemoryEngine::is_fullscreen_app_active();
            bg_grad_.Reset();
            bg_grad_w_ = 0;
            bg_grad_h_ = 0;
            update_dwm_border_color();
            refresh_accent_color();
            save_config(ini_path_, config_);
            status_is_alert_ = false;
            status_line_ = config_.snow_theme ? L"Snow theme enabled." : L"Snow theme disabled.";
            rebuild_layout();
            sync_animation_targets(false);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        case ControlId::BtnSettingsToggle:
            switch_view(view_ == ViewMode::Settings ? ViewMode::Dashboard : ViewMode::Settings);
            return;
        case ControlId::BtnBackDashboard:
            switch_view(ViewMode::Dashboard);
            return;
        case ControlId::BtnOpenGitHub: {
            std::wstring_view repo_sv = config_.update_repo;
            while (!repo_sv.empty() && repo_sv.front() == L'/') {
                repo_sv.remove_prefix(1);
            }
            const std::wstring url = L"https://github.com/" + std::wstring(repo_sv);
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
                status_is_alert_ = true;
                status_line_ = L"Could not open GitHub link.";
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return;
        }
        case ControlId::BtnMinimize:
            clear_pointer_state();
            stop_anim_timer();
            ShowWindow(hwnd_, SW_MINIMIZE);
            break;
        case ControlId::BtnClose:
            if (config_.minimize_on_close) {
                hide_to_tray();
            } else {
                DestroyWindow(hwnd_);
            }
            break;
        case ControlId::BtnSafeClean:
            start_clean_async(make_safe_options(), L"Safe Clean", ControlId::BtnSafeClean);
            break;
        case ControlId::BtnDeepClean:
            start_clean_async(config_.deep_clean, L"Deep Clean", ControlId::BtnDeepClean);
            break;
        case ControlId::BtnProcTrim0:
            handle_trim_process(0);
            return;
        case ControlId::BtnProcTrim1:
            handle_trim_process(1);
            return;
        case ControlId::BtnProcTrim2:
            handle_trim_process(2);
            return;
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
        case ControlId::BtnStepRamMinus:
        case ControlId::BtnStepRamPlus:
        case ControlId::BtnStepStandbyMinus:
        case ControlId::BtnStepStandbyPlus:
        case ControlId::BtnStepFreeMinus:
        case ControlId::BtnStepFreePlus:
        case ControlId::BtnStepCooldownMinus:
        case ControlId::BtnStepCooldownPlus:
            apply_stepper_click(id);
            save_config(ini_path_, config_);
            return;
        case ControlId::ChkAutoSafeOnly:
            config_.auto_clean_safe_only = !config_.auto_clean_safe_only;
            config_dirty = true;
            break;
        case ControlId::ChkRunAtStartup: {
            const bool target = !startup_enabled_;
            std::wstring err;
            if (set_startup_task_enabled(target, &err)) {
                startup_enabled_ = target;
                status_is_alert_ = false;
                status_line_ = target ? L"Startup task enabled." : L"Startup task removed.";
            } else {
                status_is_alert_ = true;
                status_line_ = err.empty() ? L"Failed to update startup task." : err;
            }
            rebuild_layout();
            sync_animation_targets(false);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        case ControlId::ChkStartMinimized:
            config_.start_minimized = !config_.start_minimized;
            config_dirty = true;
            break;
        case ControlId::ChkLowPrioStandby:
            config_.deep_clean.low_priority_standby_only = !config_.deep_clean.low_priority_standby_only;
            config_dirty = true;
            break;
        case ControlId::ChkAutoProtectForeground:
            config_.deep_clean.auto_protect_foreground = !config_.deep_clean.auto_protect_foreground;
            config_dirty = true;
            break;
        case ControlId::ChkMinimizeOnClose:
            config_.minimize_on_close = !config_.minimize_on_close;
            config_dirty = true;
            break;
        case ControlId::ChkSyncAccent:
            config_.sync_windows_accent = !config_.sync_windows_accent;
            refresh_accent_color();
            config_dirty = true;
            break;
        case ControlId::ChkAutoCheckUpdates:
            config_.auto_check_updates = !config_.auto_check_updates;
            config_dirty = true;
            break;
        case ControlId::BtnHotkeyCapture:
            capturing_hotkey_ = !capturing_hotkey_;
            status_is_alert_ = false;
            status_line_ = capturing_hotkey_
                ? L"Press new shortcut, or Esc to cancel."
                : make_ready_status();
            rebuild_layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        case ControlId::BtnUpdate:
            if (pending_update_.update_available) {
                start_update_install();
            } else {
                start_update_check(false);
            }
            break;
        case ControlId::BtnOpenIni:
            save_config(ini_path_, config_);
            if (reinterpret_cast<INT_PTR>(ShellExecuteW(hwnd_, L"open", ini_path_.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32) {
                status_is_alert_ = true;
                status_line_ = L"Could not open RamBai.ini.";
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        case ControlId::None:
        case ControlId::Count:
            break;
    }

    if (config_dirty) {
        save_config(ini_path_, config_);
        refresh_cached_strings();
        rebuild_layout();
        sync_animation_targets(false);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::paint(HDC hdc) {
    ensure_render_target();
    if (!dc_rt_ || !solid_brush_) {
        return;
    }

    RECT client{};
    GetClientRect(hwnd_, &client);
    const int w = static_cast<int>(client.right - client.left);
    const int h = static_cast<int>(client.bottom - client.top);
    if (w <= 0 || h <= 0) {
        return;
    }

    ensure_backbuffer(hdc, w, h);
    if (!back_dc_ || !back_bits_) {
        return;
    }

    const RECT bind_rc{0, 0, w, h};
    if (SUCCEEDED(dc_rt_->BindDC(back_dc_, &bind_rc))) {
        dc_rt_->BeginDraw();

        if (mica_enabled_) {
            dc_rt_->Clear(config_.snow_theme ? rgba(11, 19, 32, 0.42f) : rgba(13, 16, 22, 0.34f));
        } else {
            dc_rt_->Clear(config_.snow_theme ? rgba(11, 18, 30, 1.0f) : rgba(14, 17, 23, 1.0f));
            if (!bg_grad_ || bg_grad_w_ != w || bg_grad_h_ != h) {
                bg_grad_.Reset();
                const D2D1_GRADIENT_STOP bg_stops[2] = {
                    {0.0f, config_.snow_theme ? rgba(17, 28, 45, 1.0f) : rgba(19, 23, 31, 1.0f)},
                    {1.0f, config_.snow_theme ? rgba(9, 15, 25, 1.0f) : rgba(12, 15, 21, 1.0f)}
                };
                ComPtr<ID2D1GradientStopCollection> coll;
                if (SUCCEEDED(dc_rt_->CreateGradientStopCollection(bg_stops, 2, &coll)) &&
                    SUCCEEDED(dc_rt_->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties(D2D1::Point2F(0.0f, 0.0f), D2D1::Point2F(rf(w), rf(h))),
                        coll.Get(),
                        &bg_grad_
                    ))) {
                    bg_grad_w_ = w;
                    bg_grad_h_ = h;
                }
            }
            if (bg_grad_) {
                dc_rt_->FillRectangle(D2D1::RectF(0.0f, 0.0f, rf(w), rf(h)), bg_grad_.Get());
            }
            solid_brush_->SetColor(rgba(255, 255, 255, 0.11f));
            const float outer_r = dwm_rounded_ ? 0.0f : rf(sx(14));
            if (outer_r > 0.0f) {
                dc_rt_->DrawRoundedRectangle(
                    D2D1::RoundedRect(D2D1::RectF(0.5f, 0.5f, rf(w) - 0.5f, rf(h) - 0.5f), outer_r, outer_r),
                    solid_brush_.Get(),
                    1.0f
                );
            } else {
                dc_rt_->DrawRectangle(D2D1::RectF(0.5f, 0.5f, rf(w) - 0.5f, rf(h) - 0.5f), solid_brush_.Get(), 1.0f);
            }
        }

        if (config_.snow_theme) {
            paint_snow(dc_rt_.Get(), w, h);
            draw_divider(dc_rt_.Get(), 0.0f, rf(w), 0.5f, rgba(196, 234, 255, 0.16f));
        }

        const int pad = sx(24);
        const D2D1_COLOR_F col_text = rgba(244, 247, 252, 1.0f);
        const D2D1_COLOR_F col_sub = rgba(176, 186, 202, 1.0f);
        const D2D1_COLOR_F col_muted = rgba(128, 138, 156, 1.0f);
        const D2D1_COLOR_F col_divider = config_.snow_theme
            ? rgba(186, 228, 255, 0.11f)
            : rgba(255, 255, 255, 0.08f);
        const D2D1_COLOR_F col_accent = accent_color_;

        // Minimalist Header: RamBai icon + title + Admin/version pill.
        const float logo_ht = std::max(
            hover_anim_[ctrl_idx(ControlId::BtnLogoAbout)],
            view_ == ViewMode::About ? 1.0f : 0.0f
        );
        const int brand_r = (header_brand_right_ > 0) ? header_brand_right_ : (pad + sx(226));
        if (logo_ht > 0.01f) {
            fill_box(
                dc_rt_.Get(),
                D2D1::RectF(rf(pad - sx(6)), rf(sx(11)), rf(brand_r), rf(sx(45))),
                rf(sx(9)),
                rgba(255, 255, 255, 0.05f * logo_ht),
                rgba(255, 255, 255, 0.08f * logo_ht)
            );
        }

        draw_rambai_logo(
            dc_rt_.Get(),
            solid_brush_.Get(),
            rf(pad),
            rf(sx(15)),
            rf(sx(26)),
            logo_ht,
            col_accent
        );

        draw_text(
            dc_rt_.Get(),
            kAppName,
            pt_px(12.2f),
            DWRITE_FONT_WEIGHT_BOLD,
            D2D1::RectF(rf(pad + sx(34)), rf(sx(13)), rf(pad + sx(104)), rf(sx(43))),
            col_text,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );

        const bool elevated = engine_.is_elevated() && engine_.has_profile_priv();
        const D2D1_RECT_F badge_rc = D2D1::RectF(
            rf(pad + sx(104)),
            rf(sx(17)),
            rf(brand_r - sx(6)),
            rf(sx(39))
        );
        fill_box(
            dc_rt_.Get(),
            badge_rc,
            rf(sx(6)),
            rgba(255, 255, 255, 0.05f),
            elevated ? rgba(255, 255, 255, 0.10f) : rgba(244, 182, 68, 0.45f)
        );
        draw_text(
            dc_rt_.Get(),
            cached_meta_badge_,
            pt_px(8.0f),
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            badge_rc,
            elevated ? col_sub : rgba(244, 182, 68, 1.0f),
            DWRITE_TEXT_ALIGNMENT_CENTER
        );

        draw_divider(dc_rt_.Get(), 0.0f, rf(w), rf(sx(56)), col_divider);

        if (view_ == ViewMode::About) {
            paint_about(dc_rt_.Get(), w);
        } else if (view_ == ViewMode::Settings) {
            paint_settings(dc_rt_.Get(), w);
        } else {
            paint_dashboard(dc_rt_.Get(), w);
        }

        // Render interactive controls.
        const D2D1_COLOR_F col_accent_hover = accent_hover_color_;
        const D2D1_COLOR_F col_btn = rgba(24, 28, 37, mica_enabled_ ? 0.82f : 0.96f);
        const D2D1_COLOR_F col_btn_hover = rgba(36, 42, 55, 0.96f);
        const D2D1_COLOR_F col_border = rgba(255, 255, 255, 0.13f);
        const D2D1_COLOR_F col_danger = rgba(214, 58, 64, 0.96f);

        for (const auto& item : items_) {
            if (item.kind == ItemKind::BrandLogo) {
                continue;
            }
            const size_t idx = ctrl_idx(item.id);
            const float ht = hover_anim_[idx];
            const float pt = press_anim_[idx];
            const D2D1_RECT_F r = to_d2d_rect(item.rect);

            if (item.kind == ItemKind::WindowControl) {
                const float active_t = item.checked ? 1.0f : ht;
                if (active_t > 0.01f) {
                    D2D1_COLOR_F fill = item.is_danger_hover
                        ? col_danger
                        : (item.checked ? D2D1::ColorF(col_accent.r, col_accent.g, col_accent.b, 0.18f) : col_btn_hover);
                    fill = scale_rgb(fill, 1.0f - 0.12f * pt);
                    if (!item.checked) {
                        fill.a *= ht;
                    }
                    fill_box(dc_rt_.Get(), r, rf(sx(7)), fill, fill, 0.0f);
                }
                const D2D1_COLOR_F icon_col = item.checked
                    ? col_accent
                    : lerp_color(col_muted, col_text, ht);
                const float cx = (r.left + r.right) * 0.5f;
                const float cy = (r.top + r.bottom) * 0.5f;
                if (item.icon == ButtonIcon::Snowflake) {
                    draw_snowflake_icon(dc_rt_.Get(), solid_brush_.Get(), round_stroke_.Get(), cx, cy, rf(sx(6)), icon_col);
                } else if (item.icon == ButtonIcon::SettingsGear) {
                    draw_gear_icon(dc_rt_.Get(), solid_brush_.Get(), round_stroke_.Get(), cx, cy, rf(sx(6)), icon_col);
                } else if (item.id == ControlId::BtnMinimize) {
                    solid_brush_->SetColor(icon_col);
                    const float d = rf(sx(4));
                    dc_rt_->DrawLine(D2D1::Point2F(cx - d, cy), D2D1::Point2F(cx + d, cy), solid_brush_.Get(), 1.5f, round_stroke_.Get());
                } else {
                    solid_brush_->SetColor(icon_col);
                    const float d = rf(sx(4));
                    dc_rt_->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), solid_brush_.Get(), 1.5f, round_stroke_.Get());
                    dc_rt_->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx - d, cy + d), solid_brush_.Get(), 1.5f, round_stroke_.Get());
                }
            } else if (item.kind == ItemKind::Button || item.kind == ItemKind::CompactButton) {
                const bool compact = (item.kind == ItemKind::CompactButton);
                const bool enabled = is_control_enabled(item.id);
                const bool is_clean_btn = (item.id == ControlId::BtnSafeClean || item.id == ControlId::BtnDeepClean);
                const bool is_active_clean = clean_busy_ && is_clean_btn && (clean_trigger_btn_ == item.id);
                const bool is_dimmed = !enabled && !is_active_clean;
                const float eff_ht = enabled ? ht : 0.0f;
                const float eff_pt = enabled ? pt : 0.0f;

                const D2D1_COLOR_F base_fill = item.is_primary ? col_accent : col_btn;
                const D2D1_COLOR_F target_fill = item.is_primary
                    ? col_accent_hover
                    : (item.is_danger_hover ? col_danger : col_btn_hover);
                D2D1_COLOR_F fill = lerp_color(base_fill, target_fill, eff_ht);
                if (is_active_clean) {
                    const float pulse = 0.5f + 0.5f * std::sin(clean_pulse_phase_);
                    fill = lerp_color(fill, item.is_primary ? col_accent_hover : rgba(52, 62, 82, 0.96f), pulse * 0.65f);
                }
                fill = scale_rgb(fill, 1.0f - 0.10f * eff_pt);
                if (is_dimmed) {
                    fill.a *= 0.55f;
                }
                D2D1_COLOR_F border = item.is_primary
                    ? rgba(255, 255, 255, 0.18f)
                    : lerp_color(col_border, rgba(255, 255, 255, 0.24f), eff_ht);
                if (is_active_clean) {
                    border = D2D1::ColorF(col_accent.r, col_accent.g, col_accent.b, 0.72f);
                } else if (is_dimmed) {
                    border.a *= 0.55f;
                }
                D2D1_COLOR_F txt_col = item.is_primary ? contrast_text_for(fill) : col_text;
                if (is_dimmed) {
                    txt_col.a *= 0.62f;
                }
                const float btn_r = rf(sx(compact ? 8 : 10));
                fill_box(dc_rt_.Get(), r, btn_r, fill, border);

                if (item.icon == ButtonIcon::SafeClean || item.icon == ButtonIcon::DeepClean) {
                    const float icon_sz = rf(sx(14));
                    const float icon_gap = rf(sx(8));
                    const float label_px = pt_px(10.0f);
                    const float text_w = measure_text_width(item.label, label_px, DWRITE_FONT_WEIGHT_SEMI_BOLD);
                    const float group_w = icon_sz + icon_gap + text_w;
                    const float start_x = r.left + std::max(rf(sx(12)), ((r.right - r.left) - group_w) * 0.5f);
                    const float icon_cx = start_x + icon_sz * 0.5f;
                    const float mid_y = (r.top + r.bottom) * 0.5f;
                    draw_clean_icon(
                        dc_rt_.Get(),
                        solid_brush_.Get(),
                        round_stroke_.Get(),
                        icon_cx,
                        mid_y,
                        icon_sz,
                        item.icon == ButtonIcon::DeepClean,
                        txt_col
                    );
                    draw_text(
                        dc_rt_.Get(),
                        item.label,
                        label_px,
                        DWRITE_FONT_WEIGHT_SEMI_BOLD,
                        D2D1::RectF(start_x + icon_sz + icon_gap, r.top, r.right - rf(sx(8)), r.bottom),
                        txt_col,
                        DWRITE_TEXT_ALIGNMENT_LEADING
                    );
                } else {
                    draw_text(
                        dc_rt_.Get(),
                        item.label,
                        pt_px(compact ? 8.3f : 9.8f),
                        DWRITE_FONT_WEIGHT_SEMI_BOLD,
                        r,
                        txt_col,
                        DWRITE_TEXT_ALIGNMENT_CENTER
                    );
                }
            } else if (item.kind == ItemKind::Checkbox) {
                const float ct = toggle_anim_[idx];
                const float box = rf(sx(15));
                const float by = r.top + ((r.bottom - r.top) - box) * 0.5f;
                const D2D1_RECT_F br = D2D1::RectF(r.left, by, r.left + box, by + box);
                const D2D1_COLOR_F box_fill = lerp_color(rgba(20, 24, 34, 0.85f), col_accent, ct);
                const D2D1_COLOR_F box_border = lerp_color(rgba(255, 255, 255, 0.28f), col_accent, std::max(ht, ct));
                fill_box(dc_rt_.Get(), br, rf(sx(4)), box_fill, box_border);
                if (ct > 0.05f) {
                    D2D1_COLOR_F chk_col = contrast_text_for(col_accent);
                    chk_col.a = ct;
                    solid_brush_->SetColor(chk_col);
                    const float sw = std::max(1.7f, rf(sx(2)) * 0.85f);
                    const D2D1_POINT_2F p0 = D2D1::Point2F(br.left + box * 0.22f, br.top + box * 0.52f);
                    const D2D1_POINT_2F p1 = D2D1::Point2F(br.left + box * 0.43f, br.top + box * 0.74f);
                    const D2D1_POINT_2F p2 = D2D1::Point2F(br.left + box * 0.80f, br.top + box * 0.28f);
                    dc_rt_->DrawLine(p0, p1, solid_brush_.Get(), sw, round_stroke_.Get());
                    dc_rt_->DrawLine(p1, p2, solid_brush_.Get(), sw, round_stroke_.Get());
                }
                draw_text(
                    dc_rt_.Get(),
                    item.label,
                    pt_px(8.8f),
                    DWRITE_FONT_WEIGHT_NORMAL,
                    D2D1::RectF(br.right + rf(sx(8)), r.top, r.right, r.bottom),
                    lerp_color(col_sub, col_text, ht),
                    DWRITE_TEXT_ALIGNMENT_LEADING
                );
            } else if (item.kind == ItemKind::Toggle) {
                const float tt = toggle_anim_[idx];
                const float tw = rf(sx(30));
                const float th = rf(sx(16));
                const float ty = r.top + ((r.bottom - r.top) - th) * 0.5f;
                const D2D1_RECT_F tr = D2D1::RectF(r.left, ty, r.left + tw, ty + th);
                const D2D1_COLOR_F track_fill = lerp_color(rgba(40, 47, 62, 0.90f), col_accent, tt);
                const D2D1_COLOR_F track_border = lerp_color(rgba(255, 255, 255, 0.24f), col_accent, std::max(ht, tt));
                fill_box(dc_rt_.Get(), tr, th * 0.5f, track_fill, track_border);

                const float knob_r = (th - rf(sx(4))) * 0.5f;
                const float kx_off = tr.left + rf(sx(2)) + knob_r;
                const float kx_on = tr.right - rf(sx(2)) - knob_r;
                const float kx = kx_off + (kx_on - kx_off) * tt;
                const float ky = (tr.top + tr.bottom) * 0.5f;
                solid_brush_->SetColor(rgba(248, 250, 255, 1.0f));
                dc_rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kx, ky), knob_r, knob_r), solid_brush_.Get());

                draw_text(
                    dc_rt_.Get(),
                    item.label,
                    pt_px(8.8f),
                    DWRITE_FONT_WEIGHT_NORMAL,
                    D2D1::RectF(tr.right + rf(sx(8)), r.top, r.right, r.bottom),
                    lerp_color(col_sub, col_text, ht),
                    DWRITE_TEXT_ALIGNMENT_LEADING
                );
            }
        }

        if (tooltip_visible_ && !tooltip_text_.empty()) {
            const RECT* anchor = nullptr;
            for (const auto& item : items_) {
                if (item.id == tooltip_id_) {
                    anchor = &item.rect;
                    break;
                }
            }
            if (anchor) {
                const float tip_px = pt_px(7.8f);
                const float tw = measure_text_width(tooltip_text_, tip_px, DWRITE_FONT_WEIGHT_SEMI_BOLD);
                const float pad_x = rf(sx(8));
                const float pill_w = tw + pad_x * 2.0f;
                const float pill_h = rf(sx(22));
                const float cx = (rf(anchor->left) + rf(anchor->right)) * 0.5f;
                const float min_x = rf(sx(10));
                const float max_x = std::max(min_x, rf(w - sx(10)) - pill_w);
                const float tx = std::clamp(cx - pill_w * 0.5f, min_x, max_x);
                const float ty = rf(anchor->bottom + sx(6));
                const D2D1_RECT_F tip_rc = D2D1::RectF(tx, ty, tx + pill_w, ty + pill_h);
                fill_box(
                    dc_rt_.Get(),
                    tip_rc,
                    rf(sx(6)),
                    rgba(14, 19, 29, 0.96f),
                    config_.snow_theme ? rgba(132, 196, 232, 0.34f) : rgba(255, 255, 255, 0.16f),
                    1.0f
                );
                draw_text(
                    dc_rt_.Get(),
                    tooltip_text_,
                    tip_px,
                    DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    tip_rc,
                    col_text,
                    DWRITE_TEXT_ALIGNMENT_CENTER
                );
            }
        }

        const HRESULT end_hr = dc_rt_->EndDraw();
        if (end_hr == D2DERR_RECREATE_TARGET) {
            reset_device_resources();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
        if (SUCCEEDED(end_hr)) {
            BitBlt(hdc, 0, 0, w, h, back_dc_, 0, 0, SRCCOPY);
        }
    }
}

void MainWindow::paint_footer(ID2D1RenderTarget* rt, int w) {
    const int pad = sx(24);
    const D2D1_COLOR_F col_muted = rgba(134, 144, 162, 1.0f);
    const D2D1_COLOR_F col_ok = rgba(70, 214, 142, 1.0f);
    const D2D1_COLOR_F col_warn = rgba(244, 182, 68, 1.0f);

    draw_divider(rt, rf(pad), rf(w - pad), rf(sx(514)), rgba(255, 255, 255, 0.08f));

    const float foot_y = rf(sx(524));
    const float foot_h = rf(sx(24));
    const float dot_r = rf(sx(3));
    D2D1_COLOR_F dot_col = status_is_alert_ ? col_warn : col_ok;
    if (clean_busy_) {
        const float pulse = 0.5f + 0.5f * std::sin(clean_pulse_phase_);
        dot_col = lerp_color(accent_color_, rgba(200, 248, 255, 1.0f), pulse * 0.6f);
    }
    solid_brush_->SetColor(dot_col);
    rt->FillEllipse(
        D2D1::Ellipse(D2D1::Point2F(rf(pad) + dot_r, foot_y + foot_h * 0.5f), dot_r, dot_r),
        solid_brush_.Get()
    );

    const bool has_update_pill =
        (view_ == ViewMode::Dashboard) && (pending_update_.update_available || (update_busy_ && update_installing_));
    const float right_limit = has_update_pill ? rf(w - pad - sx(114)) : rf(w - pad - sx(174));

    draw_text(
        rt,
        status_line_,
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(rf(pad + sx(12)), foot_y, right_limit, foot_y + foot_h),
        col_muted,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    if (!has_update_pill) {
        draw_text(
            rt,
            cached_reclaimed_,
            pt_px(8.5f),
            DWRITE_FONT_WEIGHT_NORMAL,
            D2D1::RectF(right_limit + rf(sx(6)), foot_y, rf(w - pad), foot_y + foot_h),
            col_muted,
            DWRITE_TEXT_ALIGNMENT_TRAILING
        );
    }
}

void MainWindow::paint_dashboard(ID2D1RenderTarget* rt, int w) {
    const int pad = sx(24);
    const D2D1_COLOR_F col_text = rgba(244, 247, 252, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(176, 186, 202, 1.0f);
    const D2D1_COLOR_F col_muted = rgba(128, 138, 156, 1.0f);
    const D2D1_COLOR_F col_track = rgba(34, 40, 52, 0.92f);
    const D2D1_COLOR_F col_active = accent_color_;
    const D2D1_COLOR_F col_modified = rgba(166, 136, 238, 1.0f);
    const D2D1_COLOR_F col_standby = rgba(104, 118, 148, 0.92f);

    const D2D1_COLOR_F state_accent = (anim_state_col_.a > 0.0f) ? anim_state_col_ : col_active;
    const D2D1_COLOR_F bar_active_col = lerp_color(state_accent, rgba(164, 244, 248, 1.0f), clean_flash_ * 0.55f);

    // Split Hero: Large percentage left + Memory details right (auto-scales at 100%).
    const uint32_t display_pct = static_cast<uint32_t>(std::lround(std::clamp(anim_load_percent_, 0.0f, 100.0f)));
    if (display_pct != cached_pct_val_) {
        cached_pct_val_ = display_pct;
        cached_pct_str_ = std::format(L"{}%", display_pct);
    }
    const float pct_pt = (display_pct >= 100) ? 36.0f : 42.0f;
    draw_text(
        rt,
        cached_pct_str_,
        pt_px(pct_pt),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(rf(pad), rf(sx(74)), rf(pad + sx(174)), rf(sx(168))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const float meta_x = rf(pad + sx(180));
    const float meta_r = rf(w - pad);

    draw_text(
        rt,
        L"MEMORY IN USE",
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(meta_x, rf(sx(88)), meta_r, rf(sx(106))),
        state_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_text(
        rt,
        cached_used_total_,
        pt_px(12.2f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(meta_x, rf(sx(108)), meta_r, rf(sx(134))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_text(
        rt,
        cached_avail_,
        pt_px(9.8f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(meta_x, rf(sx(136)), meta_r, rf(sx(158))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Full-width segmented memory bar with crisp hairline gaps between segments.
    const D2D1_RECT_F bar_rc = D2D1::RectF(rf(pad), rf(sx(182)), rf(w - pad), rf(sx(192)));
    const float bar_r = (bar_rc.bottom - bar_rc.top) * 0.5f;
    const D2D1_COLOR_F bar_border = lerp_color(
        rgba(255, 255, 255, 0.06f),
        D2D1::ColorF(state_accent.r, state_accent.g, state_accent.b, 0.55f),
        clean_flash_
    );
    fill_box(rt, bar_rc, bar_r, col_track, bar_border, 1.0f);

    if (snap_.total_phys_bytes > 0) {
        if (!clip_layer_) {
            rt->CreateLayer(nullptr, &clip_layer_);
        }
        const bool geom_changed =
            !bar_geom_ ||
            bar_geom_rc_.left != bar_rc.left ||
            bar_geom_rc_.top != bar_rc.top ||
            bar_geom_rc_.right != bar_rc.right ||
            bar_geom_rc_.bottom != bar_rc.bottom;
        if (geom_changed) {
            bar_geom_.Reset();
            if (SUCCEEDED(d2d_factory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bar_rc, bar_r, bar_r), &bar_geom_))) {
                bar_geom_rc_ = bar_rc;
            }
        }
        if (clip_layer_ && bar_geom_) {
            rt->PushLayer(D2D1::LayerParameters(bar_rc, bar_geom_.Get()), clip_layer_.Get());
            float bx = bar_rc.left;
            const float bar_w = bar_rc.right - bar_rc.left;
            const float seg_gap = std::max(1.0f, rf(sx(2)) * 0.75f);
            bool drew_any = false;
            const auto draw_seg = [&](float ratio, D2D1_COLOR_F col) {
                const float seg_w = ratio * bar_w;
                if (seg_w <= 0.5f) {
                    return;
                }
                if (drew_any) {
                    bx += seg_gap;
                }
                const float max_w = std::max(0.0f, bar_rc.right - bx);
                const float sw = std::clamp(seg_w, 0.0f, max_w);
                if (sw <= 0.25f) {
                    return;
                }
                solid_brush_->SetColor(col);
                rt->FillRectangle(D2D1::RectF(bx, bar_rc.top, bx + sw, bar_rc.bottom), solid_brush_.Get());
                bx += sw;
                drew_any = true;
            };
            draw_seg(anim_active_ratio_, bar_active_col);
            draw_seg(anim_modified_ratio_, col_modified);
            draw_seg(anim_standby_ratio_, col_standby);
            rt->PopLayer();
        }
    }

    // Color-coded inline memory breakdown legend matching bar segments.
    const float leg_y = rf(sx(202));
    const float leg_h = rf(sx(22));
    const float dot_r = rf(sx(3));
    const float leg_px = pt_px(8.6f);
    float lx = rf(pad);
    const auto draw_leg_item = [&](D2D1_COLOR_F dot_col, std::wstring_view lbl, std::wstring_view val) {
        solid_brush_->SetColor(dot_col);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(lx + dot_r, leg_y + leg_h * 0.5f), dot_r, dot_r), solid_brush_.Get());
        lx += dot_r * 2.0f + rf(sx(6));
        const float lbl_w = measure_text_width(lbl, leg_px, DWRITE_FONT_WEIGHT_NORMAL) + rf(sx(4));
        draw_text(rt, lbl, leg_px, DWRITE_FONT_WEIGHT_NORMAL, D2D1::RectF(lx, leg_y, lx + lbl_w + rf(sx(4)), leg_y + leg_h), col_muted, DWRITE_TEXT_ALIGNMENT_LEADING);
        lx += lbl_w;
        const float val_w = measure_text_width(val, leg_px, DWRITE_FONT_WEIGHT_SEMI_BOLD) + rf(sx(4));
        draw_text(rt, val, leg_px, DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(lx, leg_y, std::min(rf(w - pad), lx + val_w + rf(sx(4))), leg_y + leg_h), col_text, DWRITE_TEXT_ALIGNMENT_LEADING);
        lx += val_w + rf(sx(14));
    };

    draw_leg_item(state_accent, L"Active", cached_active_);
    draw_leg_item(col_standby, L"Standby", cached_standby_);
    draw_leg_item(rgba(84, 94, 114, 1.0f), L"Free", cached_free_);

    // Top Processes section.
    draw_text(
        rt,
        L"TOP PROCESSES",
        pt_px(8.2f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(rf(pad), rf(sx(314)), rf(w - pad), rf(sx(334))),
        col_muted,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    if (top_processes_.empty()) {
        draw_text(
            rt,
            L"Process working set list unavailable.",
            pt_px(9.2f),
            DWRITE_FONT_WEIGHT_NORMAL,
            D2D1::RectF(rf(pad), rf(sx(352)), rf(w - pad), rf(sx(378))),
            col_muted,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );
    } else {
        const float px_left = rf(pad);
        const float px_mem_r = rf(w - pad - sx(76));
        const float px_name_r = px_mem_r - rf(sx(78));
        const int py0 = sx(348);
        const int pstep = sx(48);

        const ControlId trim_ids[kMaxTopProcesses] = {
            ControlId::BtnProcTrim0,
            ControlId::BtnProcTrim1,
            ControlId::BtnProcTrim2
        };
        const size_t proc_count = std::min(top_processes_.size(), kMaxTopProcesses);
        for (size_t i = 0; i < proc_count; ++i) {
            const float y0 = rf(py0 + static_cast<int>(i) * pstep);
            const float y1 = y0 + rf(sx(28));
            const float row_ht = hover_anim_[ctrl_idx(trim_ids[i])];
            const float row_fl = (trim_flash_pid_ != 0 && top_processes_[i].pid == trim_flash_pid_)
                ? trim_flash_alpha_
                : 0.0f;
            if (row_ht > 0.01f || row_fl > 0.01f) {
                const D2D1_COLOR_F hover_bg = rgba(255, 255, 255, 0.035f * row_ht);
                const D2D1_COLOR_F flash_bg = D2D1::ColorF(state_accent.r, state_accent.g, state_accent.b, 0.14f * row_fl);
                fill_box(
                    rt,
                    D2D1::RectF(rf(pad - sx(8)), y0 - rf(sx(5)), rf(w - pad + sx(8)), y1 + rf(sx(5))),
                    rf(sx(8)),
                    (row_fl > 0.01f) ? flash_bg : hover_bg,
                    rgba(0, 0, 0, 0.0f),
                    0.0f
                );
            }
            draw_text(
                rt,
                top_processes_[i].name,
                pt_px(10.0f),
                DWRITE_FONT_WEIGHT_NORMAL,
                D2D1::RectF(px_left, y0, px_name_r, y1),
                col_text,
                DWRITE_TEXT_ALIGNMENT_LEADING
            );
            draw_text(
                rt,
                cached_proc_mem_[i],
                pt_px(9.5f),
                DWRITE_FONT_WEIGHT_NORMAL,
                D2D1::RectF(px_name_r + rf(sx(6)), y0, px_mem_r, y1),
                col_sub,
                DWRITE_TEXT_ALIGNMENT_TRAILING
            );
            if (i + 1 < proc_count) {
                draw_divider(rt, rf(pad), rf(w - pad), y1 + rf(sx(10)), rgba(255, 255, 255, 0.05f));
            }
        }
    }

    paint_footer(rt, w);
}

void MainWindow::paint_settings(ID2D1RenderTarget* rt, int w) {
    const int pad = sx(24);
    const int full_w = w - pad * 2;
    const int col_gap = sx(14);
    const int col_w = (full_w - col_gap) / 2;
    const D2D1_COLOR_F col_text = rgba(244, 247, 252, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(176, 186, 202, 1.0f);
    const D2D1_COLOR_F col_accent = accent_color_;
    const D2D1_COLOR_F col_div = rgba(255, 255, 255, 0.07f);

    draw_text(
        rt,
        L"AUTO-CLEAN",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(rf(pad), rf(sx(66)), rf(w - pad), rf(sx(82))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const float step_w = rf(sx(22));
    const float val_w = rf(sx(62));
    auto draw_step_label = [&](int col, int y, const wchar_t* label, const std::wstring& val) {
        const float col_l = rf(pad + col * (col_w + col_gap));
        const float col_r = col_l + rf(col_w);
        const float val_r = col_r - step_w;
        const float val_l = val_r - val_w;
        const float y0 = rf(y);
        const float y1 = y0 + rf(sx(22));
        fill_box(
            rt,
            D2D1::RectF(val_l - step_w, y0, col_r, y1),
            rf(sx(8)),
            rgba(255, 255, 255, 0.03f),
            rgba(255, 255, 255, 0.07f),
            1.0f
        );
        draw_text(rt, label, pt_px(8.6f), DWRITE_FONT_WEIGHT_NORMAL, D2D1::RectF(col_l, y0, val_l - step_w - rf(sx(4)), y1), col_sub, DWRITE_TEXT_ALIGNMENT_LEADING);
        draw_text(rt, val, pt_px(8.4f), DWRITE_FONT_WEIGHT_SEMI_BOLD, D2D1::RectF(val_l, y0, val_r, y1), col_text, DWRITE_TEXT_ALIGNMENT_CENTER);
    };

    draw_step_label(0, sx(146), L"RAM Limit", cached_step_ram_);
    draw_step_label(1, sx(146), L"Standby", cached_step_standby_);
    draw_step_label(0, sx(174), L"Free Floor", cached_step_free_);
    draw_step_label(1, sx(174), L"Cooldown", cached_step_cooldown_);

    draw_divider(rt, rf(pad), rf(w - pad), rf(sx(202)), col_div);

    draw_text(
        rt,
        L"DEEP CLEAN TARGETS",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(rf(pad), rf(sx(208)), rf(w - pad), rf(sx(224))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_divider(rt, rf(pad), rf(w - pad), rf(sx(302)), col_div);

    draw_text(
        rt,
        L"SYSTEM & SHORTCUT",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(rf(pad), rf(sx(310)), rf(w - pad), rf(sx(326))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_text(
        rt,
        L"Global Safe-Clean Shortcut",
        pt_px(8.8f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(rf(pad), rf(sx(414)), rf(w - pad - sx(192)), rf(sx(440))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    paint_footer(rt, w);
}

void MainWindow::paint_about(ID2D1RenderTarget* rt, int w) {
    const int pad = sx(24);
    const D2D1_COLOR_F col_text = rgba(244, 247, 252, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(176, 186, 202, 1.0f);
    const D2D1_COLOR_F col_accent = accent_color_;

    draw_rambai_logo(rt, solid_brush_.Get(), rf(pad), rf(sx(80)), rf(sx(54)), 1.0f, col_accent);

    const float tx = rf(pad + sx(68));
    const float tr = rf(w - pad);
    draw_text(
        rt,
        L"RamBai",
        pt_px(15.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(tx, rf(sx(78)), tr, rf(sx(102))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_text(
        rt,
        cached_about_version_,
        pt_px(9.0f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(tx, rf(sx(102)), tr, rf(sx(120))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_text(
        rt,
        L"Created by leebayouk and Gemini",
        pt_px(9.0f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(tx, rf(sx(120)), tr, rf(sx(138))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_divider(rt, rf(pad), rf(w - pad), rf(sx(154)), rgba(255, 255, 255, 0.08f));

    draw_text(
        rt,
        L"OVERVIEW",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(rf(pad), rf(sx(168)), tr, rf(sx(186))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    static constexpr std::wstring_view body =
        L"• Live Telemetry: Reads ntdll.dll page lists directly with zero-churn process scanning.\n\n"
        L"• Safe & Deep Clean: Async standby/combine cleanup or parallel working-set trimming with foreground protection.\n\n"
        L"• Smart Automation: Auto-clean thresholds, fullscreen pause, dynamic tray % icon, and optional Snow Theme.\n\n"
        L"• Built With: C++20, Win32, Direct2D/DirectWrite, Windows 11 Dark Mica, atomic INI config, and SHA-256 updates.";

    draw_text(
        rt,
        body,
        pt_px(9.0f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(rf(pad), rf(sx(192)), tr, rf(sx(444))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );

    paint_footer(rt, w);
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
        const LRESULT res = self->handle_message(msg, wparam, lparam);
        if (msg == WM_NCDESTROY) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            self->hwnd_ = nullptr;
        }
        return res;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

LRESULT MainWindow::handle_message(UINT msg, WPARAM wparam, LPARAM lparam) {
    if (msg == msg_show_window_ && msg_show_window_ != 0) {
        show_from_tray();
        return 0;
    }

    if (msg == msg_taskbar_created_ && msg_taskbar_created_ != 0) {
        const std::wstring tip = make_tray_tooltip();
        last_tray_pct_ = snap_.memory_load_percent;
        last_tray_thresh_ = config_.auto_ram_percent_threshold;
        last_tray_tooltip_ = tip;
        tray_.create(
            hwnd_,
            d2d_factory_.Get(),
            dwrite_factory_.Get(),
            snap_.memory_load_percent,
            config_.auto_ram_percent_threshold,
            tip
        );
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
            dpi_ = GetDpiForWindow(hwnd_);
            msg_taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
            msg_show_window_ = RegisterWindowMessageW(kShowWindowMsgName);
            if (msg_show_window_ != 0) {
                ChangeWindowMessageFilterEx(hwnd_, msg_show_window_, MSGFLT_ALLOW, nullptr);
            }
            apply_dark_mica_chrome();
            fullscreen_active_ = config_.snow_theme && MemoryEngine::is_fullscreen_app_active();
            snap_ = engine_.query_snapshot();
            const std::wstring tip = make_tray_tooltip();
            last_tray_pct_ = snap_.memory_load_percent;
            last_tray_thresh_ = config_.auto_ram_percent_threshold;
            last_tray_tooltip_ = tip;
            tray_.create(
                hwnd_,
                d2d_factory_.Get(),
                dwrite_factory_.Get(),
                snap_.memory_load_percent,
                config_.auto_ram_percent_threshold,
                tip
            );
            refresh_cached_strings();
            if (!RegisterHotKey(hwnd_, kHotkeyId, config_.hotkey_modifiers | MOD_NOREPEAT, config_.hotkey_vk)) {
                status_is_alert_ = true;
                status_line_ = L"Shortcut in use (change in Settings).";
            }
            update_refresh_timer(false, true);
            if (config_.auto_check_updates) {
                start_update_check(true);
            }
            return 0;
        }

        case WM_TIMER:
            if (wparam == kTimerRefreshId) {
                refresh_telemetry();
            } else if (wparam == kTimerAnimId) {
                step_animations();
            } else if (wparam == kTimerRepeatId) {
                if (is_stepper_id(pressed_id_)) {
                    if (!stepper_repeat_fast_) {
                        stepper_repeat_fast_ = true;
                        SetTimer(hwnd_, kTimerRepeatId, kRepeatFastMs, nullptr);
                    }
                    apply_stepper_click(pressed_id_);
                    stepper_config_dirty_ = true;
                } else {
                    stop_stepper_repeat(true);
                }
            } else if (wparam == kTimerTooltipId) {
                stop_tooltip_timer();
                if (is_ui_active() && hovered_id_ == tooltip_id_ && pressed_id_ == ControlId::None) {
                    tooltip_text_ = tooltip_for_control(tooltip_id_);
                    if (!tooltip_text_.empty()) {
                        tooltip_visible_ = true;
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                }
            }
            return 0;

        case WM_HOTKEY:
            if (wparam == kHotkeyId) {
                start_clean_async(make_safe_options(), L"Shortcut Clean", ControlId::None);
            }
            return 0;

        case WM_SYSKEYDOWN:
        case WM_KEYDOWN:
            if (capturing_hotkey_) {
                if (handle_hotkey_capture(wparam)) {
                    return 0;
                }
            } else if (msg == WM_KEYDOWN && wparam == VK_ESCAPE) {
                if (view_ != ViewMode::Dashboard) {
                    switch_view(ViewMode::Dashboard);
                } else {
                    hide_to_tray();
                }
                return 0;
            } else if (msg == WM_KEYDOWN && wparam == VK_F5) {
                refresh_telemetry();
                return 0;
            } else if (msg == WM_KEYDOWN && (GetKeyState(VK_CONTROL) & 0x8000) != 0) {
                if (wparam == VK_OEM_COMMA) {
                    switch_view(view_ == ViewMode::Settings ? ViewMode::Dashboard : ViewMode::Settings);
                    return 0;
                }
                if (wparam == '1') {
                    start_clean_async(make_safe_options(), L"Safe Clean", ControlId::BtnSafeClean);
                    return 0;
                }
                if (wparam == '2') {
                    start_clean_async(config_.deep_clean, L"Deep Clean", ControlId::BtnDeepClean);
                    return 0;
                }
            }
            break;

        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_SETTINGCHANGE:
            if (config_.sync_windows_accent) {
                refresh_accent_color();
                sync_animation_targets(false);
                if (is_ui_active()) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            break;

        case WM_SETCURSOR:
            if (LOWORD(lparam) == HTCLIENT) {
                POINT pt{};
                if (GetCursorPos(&pt) && ScreenToClient(hwnd_, &pt)) {
                    const ControlId hit = hit_test(pt);
                    if (is_control_enabled(hit)) {
                        SetCursor(LoadCursorW(nullptr, IDC_HAND));
                        return TRUE;
                    }
                }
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
            const ControlId raw_hit = hit_test(pt);
            const ControlId hit = is_control_enabled(raw_hit) ? raw_hit : ControlId::None;
            if (hit != hovered_id_) {
                hovered_id_ = hit;
                stop_tooltip_timer();
                tooltip_visible_ = false;
                tooltip_id_ = hit;
                tooltip_text_ = {};
                if (pressed_id_ == ControlId::None && !tooltip_for_control(hit).empty()) {
                    SetTimer(hwnd_, kTimerTooltipId, kTooltipDelayMs, nullptr);
                    tooltip_timer_active_ = true;
                }
                ensure_anim_timer();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            mouse_tracked_ = false;
            stop_tooltip_timer();
            if (hovered_id_ != ControlId::None || tooltip_visible_) {
                hovered_id_ = ControlId::None;
                tooltip_visible_ = false;
                tooltip_id_ = ControlId::None;
                tooltip_text_ = {};
                ensure_anim_timer();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_LBUTTONDOWN: {
            stop_tooltip_timer();
            if (tooltip_visible_) {
                tooltip_visible_ = false;
                tooltip_text_ = {};
            }
            const POINT pt{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            const ControlId hit = hit_test(pt);
            if (hit == ControlId::None) {
                if (GetCapture() == hwnd_) {
                    ReleaseCapture();
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
                SendMessageW(hwnd_, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            } else if (is_control_enabled(hit)) {
                pressed_id_ = hit;
                SetCapture(hwnd_);
                if (is_stepper_id(hit)) {
                    apply_stepper_click(hit);
                    stepper_config_dirty_ = true;
                    stepper_repeat_active_ = true;
                    stepper_repeat_fast_ = false;
                    SetTimer(hwnd_, kTimerRepeatId, kRepeatInitialMs, nullptr);
                }
                ensure_anim_timer();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            const POINT pt{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            const ControlId raw_hit = hit_test(pt);
            const ControlId hit = is_control_enabled(raw_hit) ? raw_hit : ControlId::None;
            const ControlId pressed = pressed_id_;
            const bool was_stepper = is_stepper_id(pressed);
            pressed_id_ = ControlId::None;
            hovered_id_ = hit;
            if (was_stepper) {
                stop_stepper_repeat(true);
            }
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            if (pressed != ControlId::None || hit != ControlId::None) {
                ensure_anim_timer();
            }
            if (!was_stepper && hit != ControlId::None && hit == pressed) {
                handle_click(hit);
            } else if (pressed != ControlId::None) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            stop_stepper_repeat(true);
            if (pressed_id_ != ControlId::None) {
                pressed_id_ = ControlId::None;
                ensure_anim_timer();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_NCACTIVATE:
            if (IsIconic(hwnd_)) {
                break;
            }
            return TRUE;

        case WM_NCPAINT:
            return 0;

        case WM_NCLBUTTONDBLCLK:
            return 0;

        case WM_SYSCOMMAND:
            if ((wparam & 0xFFF0u) == SC_MAXIMIZE) {
                return 0;
            }
            break;

        case WM_DISPLAYCHANGE:
            clamp_window_to_monitor();
            break;

        case WM_POWERBROADCAST:
            if (wparam == PBT_APMRESUMEAUTOMATIC || wparam == PBT_APMRESUMESUSPEND) {
                QueryPerformanceCounter(&last_anim_qpc_);
                clamp_window_to_monitor();
                refresh_telemetry();
            }
            break;

        case WM_ENDSESSION:
            if (wparam == TRUE) {
                save_config(ini_path_, config_);
                tray_.destroy();
            }
            return 0;

        case WM_SIZE:
            if (wparam == SIZE_MINIMIZED) {
                was_minimized_ = true;
                clear_pointer_state();
                stop_anim_timer();
                update_refresh_timer(true);
                if (!clean_busy_) {
                    set_eco_qos(true);
                }
            } else {
                const bool restored_from_min = was_minimized_;
                was_minimized_ = false;
                if (restored_from_min) {
                    set_eco_qos(false);
                    update_refresh_timer(false);
                    fullscreen_active_ = config_.snow_theme && MemoryEngine::is_fullscreen_app_active();
                    snap_ = engine_.query_snapshot();
                    update_tray_if_changed();
                    if (view_ == ViewMode::Dashboard) {
                        refresh_top_processes();
                    }
                }
                if (restored_from_min) {
                    refresh_cached_strings();
                }
                rebuild_layout();
                if (restored_from_min) {
                    sync_animation_targets(true);
                }
                if (clean_busy_) {
                    ensure_anim_timer(kAnimIntervalMs);
                } else if (config_.snow_theme && !fullscreen_active_) {
                    ensure_anim_timer(snow_interval_ms());
                }
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_ACTIVATE: {
            window_focused_ = (LOWORD(wparam) != WA_INACTIVE);
            if (!window_focused_) {
                const bool had_state =
                    (hovered_id_ != ControlId::None || pressed_id_ != ControlId::None || capturing_hotkey_ || tooltip_visible_);
                stop_tooltip_timer();
                stop_stepper_repeat(true);
                tooltip_visible_ = false;
                tooltip_id_ = ControlId::None;
                tooltip_text_ = {};
                hovered_id_ = ControlId::None;
                pressed_id_ = ControlId::None;
                mouse_tracked_ = false;
                if (capturing_hotkey_) {
                    capturing_hotkey_ = false;
                    status_is_alert_ = false;
                    status_line_ = make_ready_status();
                    rebuild_layout();
                }
                if (had_state) {
                    ensure_anim_timer();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                } else if (config_.snow_theme && !fullscreen_active_ && anim_timer_active_ && anim_timer_interval_ == kSnowIntervalMs) {
                    ensure_anim_timer(kSnowUnfocusedIntervalMs);
                }
            } else if (config_.snow_theme && !fullscreen_active_ && anim_timer_active_ && anim_timer_interval_ == kSnowUnfocusedIntervalMs) {
                ensure_anim_timer(kSnowIntervalMs);
            }
            break;
        }

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wparam);
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            const int new_w = sx(kLogicalWidth);
            const int new_h = sx(kLogicalHeight);
            SetWindowPos(
                hwnd_,
                nullptr,
                suggested->left,
                suggested->top,
                new_w,
                new_h,
                SWP_NOZORDER | SWP_NOACTIVATE
            );
            clamp_window_to_monitor();
            text_formats_.clear();
            text_width_cache_.clear();
            bg_grad_.Reset();
            bg_grad_w_ = 0;
            bg_grad_h_ = 0;
            bar_geom_.Reset();
            update_window_region(new_w, new_h);
            tray_.refresh_icon();
            rebuild_layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case kMsgUpdateCheckDone: {
            std::unique_ptr<UpdateInfo> info(reinterpret_cast<UpdateInfo*>(lparam));
            update_busy_ = false;
            update_installing_ = false;
            if (info && info->success) {
                status_is_alert_ = false;
                if (info->update_available) {
                    pending_update_ = *info;
                    status_line_ = std::format(L"Update {} available.", info->latest_tag);
                } else {
                    pending_update_ = UpdateInfo{};
                    if (!update_silent_check_) {
                        status_line_ = std::format(L"Up to date (v{}).", kAppVersionW);
                    }
                }
            } else if (!update_silent_check_) {
                status_is_alert_ = true;
                status_line_ = L"Update check failed.";
            }
            rebuild_layout();
            if (is_ui_active()) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case kMsgUpdateInstallDone: {
            std::unique_ptr<UpdateInstallResult> res(reinterpret_cast<UpdateInstallResult*>(lparam));
            update_busy_ = false;
            update_installing_ = false;
            if (res && res->success) {
                DestroyWindow(hwnd_);
                return 0;
            }
            status_is_alert_ = true;
            status_line_ = res ? res->message : L"Update failed.";
            rebuild_layout();
            if (is_ui_active()) {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case kMsgCleanDone: {
            if (clean_thread_.joinable()) {
                clean_thread_.join();
            }
            std::unique_ptr<CleanDonePayload> done(reinterpret_cast<CleanDonePayload*>(lparam));
            clean_busy_ = false;
            clean_trigger_btn_ = ControlId::None;
            if (done) {
                const CleanReport& rep = done->report;
                snap_ = done->snap;
                update_tray_if_changed();
                status_is_alert_ = (rep.steps_failed > 0);

                const uint64_t gained = (rep.avail_delta_bytes > 0)
                    ? static_cast<uint64_t>(rep.avail_delta_bytes)
                    : 0ULL;
                config_.lifetime_reclaimed_bytes += gained;
                ++config_.lifetime_clean_count;
                save_config(ini_path_, config_);

                if (rep.steps_failed == 0) {
                    status_line_ = std::format(
                        L"{}: {} in {} ms",
                        done->tag,
                        MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
                        rep.elapsed_ms
                    );
                } else {
                    status_line_ = std::format(
                        L"{}: {} ({} failed)",
                        done->tag,
                        MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
                        rep.steps_failed
                    );
                }
                if (is_ui_active()) {
                    clean_flash_ = 1.0f;
                }
            }
            if (is_ui_active()) {
                if (view_ == ViewMode::Dashboard) {
                    refresh_top_processes();
                }
                refresh_cached_strings();
                rebuild_layout();
                sync_animation_targets(false);
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else {
                refresh_cached_strings();
                rebuild_layout();
                set_eco_qos(true);
                trim_self_working_set();
            }
            return 0;
        }

        case kMsgTrayIcon:
            if (lparam == WM_MBUTTONUP) {
                start_clean_async(make_safe_options(), L"Tray Quick Clean", ControlId::None);
            } else if (lparam == WM_LBUTTONUP) {
                if (is_ui_active()) {
                    hide_to_tray();
                } else {
                    show_from_tray();
                }
            } else if (lparam == WM_RBUTTONUP) {
                const std::wstring upd_text = pending_update_.update_available
                    ? (L"Install Update " + pending_update_.latest_tag)
                    : L"Check for Updates";
                tray_.show_context_menu(
                    hwnd_,
                    is_ui_active(),
                    config_.auto_clean_enabled,
                    config_.deep_clean.low_priority_standby_only,
                    upd_text
                );
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wparam)) {
                case kCmdShowHide:
                    if (is_ui_active()) {
                        hide_to_tray();
                    } else {
                        show_from_tray();
                    }
                    break;
                case kCmdSafeClean:
                    start_clean_async(make_safe_options(), L"Tray Safe Clean", ControlId::None);
                    break;
                case kCmdDeepClean:
                    start_clean_async(config_.deep_clean, L"Tray Deep Clean", ControlId::None);
                    break;
                case kCmdToggleAuto:
                    handle_click(ControlId::ChkAutoClean);
                    break;
                case kCmdToggleLowPrioStandby:
                    handle_click(ControlId::ChkLowPrioStandby);
                    break;
                case kCmdOpenSettings:
                    show_from_tray();
                    switch_view(ViewMode::Settings);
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
            if (config_.minimize_on_close) {
                hide_to_tray();
            } else {
                DestroyWindow(hwnd_);
            }
            return 0;

        case WM_DESTROY: {
            {
                std::lock_guard<std::mutex> lock(update_bridge_->mu);
                update_bridge_->hwnd = nullptr;
            }
            drain_posted_payloads<UpdateInfo>(hwnd_, kMsgUpdateCheckDone);
            drain_posted_payloads<UpdateInstallResult>(hwnd_, kMsgUpdateInstallDone);
            drain_posted_payloads<CleanDonePayload>(hwnd_, kMsgCleanDone);

            KillTimer(hwnd_, kTimerRefreshId);
            stop_stepper_repeat(true);
            stop_tooltip_timer();
            stop_anim_timer();
            UnregisterHotKey(hwnd_, kHotkeyId);
            tray_.destroy();
            text_formats_.clear();
            text_width_cache_.clear();
            reset_device_resources();
            release_backbuffer();
            PostQuitMessage(0);
            return 0;
        }
    }

    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

}  // namespace rambai
