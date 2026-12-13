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
#include <thread>

namespace rambai {

using Microsoft::WRL::ComPtr;

namespace {

constexpr wchar_t kWindowClassName[] = L"RamBaiMainWindowClass";
constexpr UINT_PTR kTimerRefreshId = 1;
constexpr UINT_PTR kTimerAnimId = 2;
constexpr UINT kAnimIntervalMs = 10;
constexpr int kHotkeyId = 1;
constexpr size_t kMaxHistorySamples = 60;
constexpr size_t kMaxTopProcesses = 3;
constexpr size_t kMaxExclusionChips = 6;

constexpr UINT kMsgUpdateCheckDone = WM_APP + 10;
constexpr UINT kMsgUpdateInstallDone = WM_APP + 11;

constexpr int kLogicalWidth = 532;
constexpr int kLogicalHeight = 668;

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
    const float pad = s * 0.04f;
    const float w = s - pad * 2.0f;
    const D2D1_RECT_F outer = D2D1::RectF(x + pad, y + pad, x + pad + w, y + pad + w);
    const float cr = s * 0.28f;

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

    if (!solid_brush) {
        return;
    }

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
        std::max(1.25f, s * 0.055f)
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

    solid_brush->SetColor(rgba(16, 20, 30, 1.0f));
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

    solid_brush->SetColor(rgba(56, 218, 198, 1.0f));
    const float pin_w = std::max(1.4f, s * 0.065f);
    const float pin_h = std::max(2.2f, s * 0.11f);
    const float pin_y = chip_y + chip_h + s * 0.045f;
    for (int i = 0; i < 5; ++i) {
        const float pin_x = chip_x + chip_w * (0.06f + static_cast<float>(i) * 0.205f);
        rt->FillRectangle(D2D1::RectF(pin_x, pin_y, pin_x + pin_w, pin_y + pin_h), solid_brush);
    }
}

void draw_gauge_arc(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid_brush,
    ID2D1StrokeStyle* stroke_style,
    float cx,
    float cy,
    float radius,
    float thickness,
    float percent,
    D2D1_COLOR_F color
) {
    if (!solid_brush) {
        return;
    }

    const float clamped = std::clamp(percent, 0.0f, 100.0f);
    if (clamped <= 0.05f) {
        return;
    }

    solid_brush->SetColor(color);
    if (clamped >= 99.95f) {
        rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy), radius, radius), solid_brush, thickness);
        return;
    }

    const float sweep_deg = clamped * 3.6f;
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
            rt->DrawGeometry(geom.Get(), solid_brush, thickness, stroke_style);
        }
    }
}

void draw_sparkline(
    ID2D1Factory* factory,
    ID2D1RenderTarget* rt,
    ID2D1SolidColorBrush* solid_brush,
    ID2D1StrokeStyle* stroke_style,
    D2D1_RECT_F rect,
    float radius,
    const std::deque<uint32_t>& samples,
    D2D1_COLOR_F line_col
) {
    if (!solid_brush) {
        return;
    }

    const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rect, radius, radius);
    solid_brush->SetColor(rgba(14, 18, 26, 0.72f));
    rt->FillRoundedRectangle(rr, solid_brush);
    solid_brush->SetColor(rgba(255, 255, 255, 0.09f));
    const D2D1_RECT_F inset = D2D1::RectF(
        rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f
    );
    rt->DrawRoundedRectangle(D2D1::RoundedRect(inset, std::max(0.0f, radius - 0.5f), std::max(0.0f, radius - 0.5f)), solid_brush, 1.0f);

    if (samples.size() < 2) {
        return;
    }

    const float pad_x = 5.0f;
    const float pad_y = 5.0f;
    const float inner_w = std::max(1.0f, (rect.right - rect.left) - pad_x * 2.0f);
    const float inner_h = std::max(1.0f, (rect.bottom - rect.top) - pad_y * 2.0f);
    const float x0 = rect.left + pad_x;
    const float y_bot = rect.bottom - pad_y;

    const size_t n = samples.size();
    const float step_x = inner_w / static_cast<float>(kMaxHistorySamples - 1);
    const float start_x = x0 + inner_w - step_x * static_cast<float>(n - 1);

    auto pt_for = [&](size_t idx) -> D2D1_POINT_2F {
        const float clamped = static_cast<float>(std::min<uint32_t>(samples[idx], 100));
        const float px = start_x + step_x * static_cast<float>(idx);
        const float py = y_bot - (clamped / 100.0f) * inner_h;
        return D2D1::Point2F(px, py);
    };

    ComPtr<ID2D1PathGeometry> area_geom;
    ComPtr<ID2D1GeometrySink> area_sink;
    if (SUCCEEDED(factory->CreatePathGeometry(&area_geom)) && SUCCEEDED(area_geom->Open(&area_sink))) {
        const D2D1_POINT_2F p0 = pt_for(0);
        area_sink->BeginFigure(D2D1::Point2F(p0.x, y_bot), D2D1_FIGURE_BEGIN_FILLED);
        area_sink->AddLine(p0);
        for (size_t i = 1; i < n; ++i) {
            area_sink->AddLine(pt_for(i));
        }
        const D2D1_POINT_2F plast = pt_for(n - 1);
        area_sink->AddLine(D2D1::Point2F(plast.x, y_bot));
        area_sink->EndFigure(D2D1_FIGURE_END_CLOSED);
        if (SUCCEEDED(area_sink->Close())) {
            solid_brush->SetColor(D2D1::ColorF(line_col.r, line_col.g, line_col.b, 0.22f));
            rt->FillGeometry(area_geom.Get(), solid_brush);
        }
    }

    ComPtr<ID2D1PathGeometry> line_geom;
    ComPtr<ID2D1GeometrySink> line_sink;
    if (SUCCEEDED(factory->CreatePathGeometry(&line_geom)) && SUCCEEDED(line_geom->Open(&line_sink))) {
        line_sink->BeginFigure(pt_for(0), D2D1_FIGURE_BEGIN_HOLLOW);
        for (size_t i = 1; i < n; ++i) {
            line_sink->AddLine(pt_for(i));
        }
        line_sink->EndFigure(D2D1_FIGURE_END_OPEN);
        if (SUCCEEDED(line_sink->Close())) {
            solid_brush->SetColor(line_col);
            rt->DrawGeometry(line_geom.Get(), solid_brush, 1.6f, stroke_style);
        }
    }
}

}  // namespace

MainWindow::MainWindow(MemoryEngine& engine, AppConfig& config, std::wstring ini_path)
    : engine_(engine),
      config_(config),
      ini_path_(std::move(ini_path)),
      accent_color_(rgba(68, 152, 255, 1.0f)),
      accent_hover_color_(rgba(96, 172, 255, 1.0f)) {
    QueryPerformanceFrequency(&qpc_freq_);
    QueryPerformanceCounter(&last_anim_qpc_);
    status_line_ = std::format(
        L"Ready  •  Global Shortcut: {}",
        format_hotkey(config_.hotkey_modifiers, config_.hotkey_vk)
    );
}

MainWindow::~MainWindow() {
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

void MainWindow::draw_text(
    ID2D1RenderTarget* rt,
    const std::wstring& text,
    float font_px,
    DWRITE_FONT_WEIGHT weight,
    D2D1_RECT_F rect,
    D2D1_COLOR_F color,
    DWRITE_TEXT_ALIGNMENT h_align,
    DWRITE_PARAGRAPH_ALIGNMENT v_align,
    bool wrap
) {
    if (!solid_brush_) {
        return;
    }
    IDWriteTextFormat* fmt = get_text_format(font_px, weight, h_align, v_align, wrap);
    if (!fmt) {
        return;
    }
    solid_brush_->SetColor(color);
    rt->DrawTextW(
        text.c_str(),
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

void MainWindow::refresh_accent_color() noexcept {
    accent_color_ = rgba(68, 152, 255, 1.0f);
    accent_hover_color_ = rgba(96, 172, 255, 1.0f);

    if (!config_.sync_windows_accent) {
        return;
    }

    DWORD argb = 0;
    BOOL opaque = FALSE;
    if (SUCCEEDED(DwmGetColorizationColor(&argb, &opaque))) {
        float r = static_cast<float>((argb >> 16) & 0xFFu) / 255.0f;
        float g = static_cast<float>((argb >> 8) & 0xFFu) / 255.0f;
        float b = static_cast<float>(argb & 0xFFu) / 255.0f;

        // Keep dark accent colors legible against dark Mica surfaces.
        const float luma = 0.2126f * r + 0.7152f * g + 0.0722f * b;
        if (luma < 0.34f) {
            const float boost = (0.34f - luma) * 1.15f;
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
    return d2d_factory_ != nullptr && dwrite_factory_ != nullptr && dc_rt_ != nullptr;
}

void MainWindow::ensure_render_target() {
    if ((dc_rt_ && solid_brush_) || !d2d_factory_ || !dwrite_factory_) {
        return;
    }
    if (dc_rt_ && !solid_brush_) {
        dc_rt_.Reset();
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
            dc_rt_.Reset();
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
    // Windows 10 fallback for rounded outer corners when DWM corner preference is unavailable.
    const int d = sx(24);
    HRGN rgn = CreateRoundRectRgn(0, 0, w + 1, h + 1, d, d);
    if (rgn) {
        if (!SetWindowRgn(hwnd_, rgn, TRUE)) {
            DeleteObject(rgn);
        }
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
    rebuild_layout();
    sync_animation_targets(true);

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
    const HRESULT corner_hr =
        DwmSetWindowAttribute(hwnd_, kDwmWindowCornerPreference, &corner, sizeof(corner));
    dwm_rounded_ = SUCCEEDED(corner_hr);

    const COLORREF border = RGB(74, 84, 106);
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

float MainWindow::get_anim_value(
    const std::unordered_map<int, float>& map,
    ControlId id,
    float fallback
) const noexcept {
    if (const auto it = map.find(static_cast<int>(id)); it != map.end()) {
        return it->second;
    }
    return fallback;
}

void MainWindow::sync_animation_targets(bool snap_immediately) {
    const float target_load = static_cast<float>(std::min<uint32_t>(snap_.memory_load_percent, 100));
    float target_active = 0.0f;
    float target_mod = 0.0f;
    float target_standby = 0.0f;
    if (snap_.total_phys_bytes > 0) {
        const double inv = 1.0 / static_cast<double>(snap_.total_phys_bytes);
        target_active = static_cast<float>(std::clamp(static_cast<double>(snap_.active_bytes) * inv, 0.0, 1.0));
        target_mod = static_cast<float>(std::clamp(static_cast<double>(snap_.modified_bytes) * inv, 0.0, 1.0));
        target_standby = static_cast<float>(std::clamp(static_cast<double>(snap_.standby_bytes) * inv, 0.0, 1.0));
    }

    if (snap_immediately || !anim_initialized_) {
        anim_load_percent_ = target_load;
        anim_active_ratio_ = target_active;
        anim_modified_ratio_ = target_mod;
        anim_standby_ratio_ = target_standby;
        for (const auto& item : items_) {
            const int key = static_cast<int>(item.id);
            if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Checkbox) {
                toggle_anim_[key] = item.checked ? 1.0f : 0.0f;
            }
            hover_anim_[key] = (item.id == hovered_id_) ? 1.0f : 0.0f;
            press_anim_[key] = (item.id == pressed_id_) ? 1.0f : 0.0f;
        }
        anim_initialized_ = true;
        return;
    }

    for (const auto& item : items_) {
        const int key = static_cast<int>(item.id);
        if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Checkbox) {
            toggle_anim_.try_emplace(key, item.checked ? 1.0f : 0.0f);
        }
        hover_anim_.try_emplace(key, 0.0f);
        press_anim_.try_emplace(key, 0.0f);
    }

    ensure_anim_timer();
}

bool MainWindow::is_ui_active() const noexcept {
    return hwnd_ != nullptr && IsWindowVisible(hwnd_) != FALSE && IsIconic(hwnd_) == FALSE;
}

void MainWindow::hide_to_tray() {
    if (hwnd_ && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    hovered_id_ = ControlId::None;
    pressed_id_ = ControlId::None;
    mouse_tracked_ = false;
    capturing_hotkey_ = false;
    hover_anim_.clear();
    press_anim_.clear();
    stop_anim_timer();
    if (hwnd_) {
        ShowWindow(hwnd_, SW_HIDE);
    }
    trim_self_working_set();
}

void MainWindow::show_from_tray() {
    if (!hwnd_) {
        return;
    }
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd_);
    refresh_top_processes();
    rebuild_layout();
    sync_animation_targets(true);
    refresh_telemetry();
}

void MainWindow::ensure_anim_timer() {
    if (!is_ui_active() || anim_timer_active_) {
        return;
    }
    QueryPerformanceCounter(&last_anim_qpc_);
    SetTimer(hwnd_, kTimerAnimId, kAnimIntervalMs, nullptr);
    anim_timer_active_ = true;
}

void MainWindow::stop_anim_timer() noexcept {
    if (hwnd_ && anim_timer_active_) {
        KillTimer(hwnd_, kTimerAnimId);
    }
    anim_timer_active_ = false;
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
    if (snap_.total_phys_bytes > 0) {
        const double inv = 1.0 / static_cast<double>(snap_.total_phys_bytes);
        target_active = static_cast<float>(std::clamp(static_cast<double>(snap_.active_bytes) * inv, 0.0, 1.0));
        target_mod = static_cast<float>(std::clamp(static_cast<double>(snap_.modified_bytes) * inv, 0.0, 1.0));
        target_standby = static_cast<float>(std::clamp(static_cast<double>(snap_.standby_bytes) * inv, 0.0, 1.0));
    }

    any_active |= damp_towards(anim_load_percent_, target_load, 8.5f, dt, 0.05f);
    any_active |= damp_towards(anim_active_ratio_, target_active, 9.0f, dt, 0.0005f);
    any_active |= damp_towards(anim_modified_ratio_, target_mod, 9.0f, dt, 0.0005f);
    any_active |= damp_towards(anim_standby_ratio_, target_standby, 9.0f, dt, 0.0005f);

    for (const auto& item : items_) {
        const int key = static_cast<int>(item.id);
        const float hover_target = (item.id == hovered_id_) ? 1.0f : 0.0f;
        const float press_target = (item.id == pressed_id_) ? 1.0f : 0.0f;

        float& h_val = hover_anim_[key];
        any_active |= damp_towards(h_val, hover_target, 22.0f, dt, 0.005f);

        float& p_val = press_anim_[key];
        any_active |= damp_towards(p_val, press_target, 30.0f, dt, 0.005f);

        if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Checkbox) {
            auto [it, inserted] = toggle_anim_.try_emplace(key, item.checked ? 1.0f : 0.0f);
            if (!inserted) {
                const float t_target = item.checked ? 1.0f : 0.0f;
                any_active |= damp_towards(it->second, t_target, 20.0f, dt, 0.005f);
            }
        }
    }

    InvalidateRect(hwnd_, nullptr, FALSE);
    if (!any_active) {
        stop_anim_timer();
    }
}

void MainWindow::switch_view(ViewMode next_view) {
    view_ = next_view;
    capturing_hotkey_ = false;
    hovered_id_ = ControlId::None;
    pressed_id_ = ControlId::None;
    hover_anim_.clear();
    press_anim_.clear();
    if (view_ == ViewMode::Dashboard) {
        refresh_top_processes();
    } else if (view_ == ViewMode::Settings) {
        startup_enabled_ = is_startup_task_enabled();
    }
    rebuild_layout();
    for (const auto& item : items_) {
        const int key = static_cast<int>(item.id);
        if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Checkbox) {
            toggle_anim_[key] = item.checked ? 1.0f : 0.0f;
        }
    }
    if (hwnd_ && IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::rebuild_layout() {
    items_.clear();

    RECT client{};
    const int w = (hwnd_ && GetClientRect(hwnd_, &client) && client.right > client.left)
        ? static_cast<int>(client.right - client.left)
        : sx(kLogicalWidth);
    const int pad = sx(20);
    const int full_w = w - pad * 2;
    const int gap = sx(12);
    const int half_w = (full_w - gap) / 2;

    // Large clickable brand logo area (top-left).
    items_.push_back({
        ControlId::BtnLogoAbout,
        {pad, sx(14), pad + sx(226), sx(60)},
        L"",
        ItemKind::BrandLogo,
        false,
        false,
        view_ == ViewMode::About
    });

    // Frameless window controls + Settings toggle (top-right, centered on logo y=37).
    const int ctrl_y = sx(23);
    const int ctrl_h = sx(28);
    const int ctrl_w = sx(30);
    const int set_w = sx(66);
    const int close_l = w - pad - ctrl_w;
    const int min_l = close_l - sx(6) - ctrl_w;
    const int set_r = min_l - sx(8);
    const int set_l = set_r - set_w;

    items_.push_back({
        ControlId::BtnSettingsToggle,
        {set_l, ctrl_y, set_r, ctrl_y + ctrl_h},
        view_ == ViewMode::Settings ? L"Done" : L"Settings",
        ItemKind::CompactButton,
        view_ == ViewMode::Settings,
        false,
        view_ == ViewMode::Settings
    });
    items_.push_back({
        ControlId::BtnMinimize,
        {min_l, ctrl_y, min_l + ctrl_w, ctrl_y + ctrl_h},
        L"Minimize",
        ItemKind::WindowControl,
        false,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnClose,
        {close_l, ctrl_y, close_l + ctrl_w, ctrl_y + ctrl_h},
        config_.minimize_on_close ? L"Hide to System Tray" : L"Exit RamBai",
        ItemKind::WindowControl,
        false,
        true,
        false
    });

    if (view_ == ViewMode::About) {
        const int foot_btn_y = sx(590);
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

    if (view_ == ViewMode::Settings) {
        const int card_in_x = pad + sx(16);
        const int card_in_w = full_w - sx(32);
        const int card_right = card_in_x + card_in_w;

        // Card 1: Smart Auto-Clean Thresholds (4 stepper rows).
        const int step_w = sx(26);
        const int step_h = sx(22);
        const int val_w = sx(74);
        const int row_y0 = sx(94);
        const int row_step = sx(26);

        const ControlId minus_ids[4] = {
            ControlId::BtnStepRamMinus,
            ControlId::BtnStepStandbyMinus,
            ControlId::BtnStepFreeMinus,
            ControlId::BtnStepCooldownMinus
        };
        const ControlId plus_ids[4] = {
            ControlId::BtnStepRamPlus,
            ControlId::BtnStepStandbyPlus,
            ControlId::BtnStepFreePlus,
            ControlId::BtnStepCooldownPlus
        };

        for (int i = 0; i < 4; ++i) {
            const int y = row_y0 + i * row_step;
            items_.push_back({
                minus_ids[i],
                {card_right - step_w * 2 - val_w, y, card_right - step_w - val_w, y + step_h},
                L"-",
                ItemKind::CompactButton,
                false,
                false,
                false
            });
            items_.push_back({
                plus_ids[i],
                {card_right - step_w, y, card_right, y + step_h},
                L"+",
                ItemKind::CompactButton,
                false,
                false,
                false
            });
        }

        // Card 2: System, Startup & Shortcut toggles (2x4 grid + hotkey button).
        const int col_gap = sx(14);
        const int col_w = (card_in_w - col_gap) / 2;
        const int tog_y0 = sx(242);
        const int tog_h = sx(22);
        const int tog_step = sx(26);

        auto add_tog = [&](ControlId id, int col, int row, const wchar_t* label, bool checked) {
            const int x = card_in_x + col * (col_w + col_gap);
            const int y = tog_y0 + row * tog_step;
            items_.push_back({id, {x, y, x + col_w, y + tog_h}, label, ItemKind::Toggle, false, false, checked});
        };

        add_tog(ControlId::ChkRunAtStartup, 0, 0, L"Run at Startup (No UAC)", startup_enabled_);
        add_tog(ControlId::ChkStartMinimized, 1, 0, L"Start Minimized to Tray", config_.start_minimized);
        add_tog(ControlId::ChkAutoSafeOnly, 0, 1, L"Auto-Clean Safe Mode Only", config_.auto_clean_safe_only);
        add_tog(ControlId::ChkLowPrioStandby, 1, 1, L"Low-Priority Standby Only", config_.deep_clean.low_priority_standby_only);
        add_tog(ControlId::ChkAutoProtectForeground, 0, 2, L"Auto-Protect Foreground App", config_.deep_clean.auto_protect_foreground);
        add_tog(ControlId::ChkMinimizeOnClose, 1, 2, L"Minimize to Tray on Close", config_.minimize_on_close);
        add_tog(ControlId::ChkSyncAccent, 0, 3, L"Sync Windows Accent", config_.sync_windows_accent);
        add_tog(ControlId::ChkAutoCheckUpdates, 1, 3, L"Check Updates on Launch", config_.auto_check_updates);

        const int hk_y = sx(352);
        const std::wstring hk_label = capturing_hotkey_
            ? L"Press Key Combination..."
            : format_hotkey(config_.hotkey_modifiers, config_.hotkey_vk);
        items_.push_back({
            ControlId::BtnHotkeyCapture,
            {card_right - sx(210), hk_y, card_right, hk_y + sx(26)},
            hk_label,
            ItemKind::CompactButton,
            capturing_hotkey_,
            false,
            capturing_hotkey_
        });

        // Card 3: Process Exclusions (clickable chips + Clear All).
        const int clr_y = sx(404);
        items_.push_back({
            ControlId::BtnClearExclusions,
            {card_right - sx(82), clr_y, card_right, clr_y + sx(22)},
            L"Clear All",
            ItemKind::CompactButton,
            false,
            true,
            false
        });

        const ControlId chip_ids[kMaxExclusionChips] = {
            ControlId::BtnExclChip0,
            ControlId::BtnExclChip1,
            ControlId::BtnExclChip2,
            ControlId::BtnExclChip3,
            ControlId::BtnExclChip4,
            ControlId::BtnExclChip5
        };
        const size_t chip_count = std::min(kMaxExclusionChips, config_.deep_clean.excluded_processes.size());
        const int chip_gap = sx(8);
        const int chip_w = (card_in_w - chip_gap * 2) / 3;
        const int chip_h = sx(24);
        const int chip_y0 = sx(436);
        const int chip_step = sx(28);

        for (size_t i = 0; i < chip_count; ++i) {
            const int col = static_cast<int>(i % 3);
            const int row = static_cast<int>(i / 3);
            const int cx = card_in_x + col * (chip_w + chip_gap);
            const int cy = chip_y0 + row * chip_step;
            items_.push_back({
                chip_ids[i],
                {cx, cy, cx + chip_w, cy + chip_h},
                config_.deep_clean.excluded_processes[i] + L"  ×",
                ItemKind::Chip,
                false,
                true,
                false
            });
        }

        // Card 4: Reclaimed Statistics reset button.
        const int stat_btn_y = sx(538);
        items_.push_back({
            ControlId::BtnResetStats,
            {card_right - sx(112), stat_btn_y, card_right, stat_btn_y + sx(26)},
            L"Reset Lifetime",
            ItemKind::CompactButton,
            false,
            true,
            false
        });

        // Footer buttons.
        const int foot_btn_y = sx(590);
        const int foot_btn_h = sx(38);
        items_.push_back({
            ControlId::BtnOpenIni,
            {pad, foot_btn_y, pad + half_w, foot_btn_y + foot_btn_h},
            L"Open RamBai.ini",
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

    // Dashboard primary clean action buttons.
    const int btn_y = sx(240);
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

    const int card_in_x = pad + sx(16);
    const int card_in_w = full_w - sx(32);
    const int card_right = card_in_x + card_in_w;

    // Top Memory Processes card (rows aligned evenly inside y=290..402).
    const ControlId protect_ids[kMaxTopProcesses] = {
        ControlId::BtnProcProtect0,
        ControlId::BtnProcProtect1,
        ControlId::BtnProcProtect2
    };
    const ControlId trim_ids[kMaxTopProcesses] = {
        ControlId::BtnProcTrim0,
        ControlId::BtnProcTrim1,
        ControlId::BtnProcTrim2
    };
    const int proc_y0 = sx(321);
    const int proc_step = sx(26);
    const int proc_btn_h = sx(21);
    const int trim_w = sx(48);
    const int prot_w = sx(68);

    for (size_t i = 0; i < top_processes_.size() && i < kMaxTopProcesses; ++i) {
        const int py = proc_y0 + static_cast<int>(i) * proc_step;
        const bool excluded = is_process_excluded(config_, top_processes_[i].name);
        items_.push_back({
            protect_ids[i],
            {card_right - trim_w - sx(6) - prot_w, py, card_right - trim_w - sx(6), py + proc_btn_h},
            excluded ? L"Protected" : L"Protect",
            ItemKind::CompactButton,
            excluded,
            false,
            excluded
        });
        items_.push_back({
            trim_ids[i],
            {card_right - trim_w, py, card_right, py + proc_btn_h},
            L"Trim",
            ItemKind::CompactButton,
            false,
            false,
            false
        });
    }

    // Deep Clean targets inside card (2x3 grid).
    const int col_gap = sx(14);
    const int col_w = (card_in_w - col_gap) / 2;
    const int chk_y0 = sx(442);
    const int chk_h = sx(22);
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
    const int tog_y = sx(544);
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
    const int util_y = sx(595);
    const int util_h = sx(26);
    const int ini_w = sx(132);
    const int upd_w = sx(152);

    std::wstring upd_label = L"Check for Updates";
    bool upd_primary = false;
    if (update_busy_) {
        upd_label = update_installing_ ? L"Installing Update..." : L"Checking Updates...";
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
        {card_right - ini_w - sx(8) - upd_w, util_y, card_right - ini_w - sx(8), util_y + util_h},
        upd_label,
        ItemKind::CompactButton,
        upd_primary,
        false,
        false
    });
    items_.push_back({
        ControlId::BtnOpenIni,
        {card_right - ini_w, util_y, card_right, util_y + util_h},
        L"Edit Configuration",
        ItemKind::CompactButton,
        false,
        false,
        false
    });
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

void MainWindow::refresh_telemetry() {
    snap_ = engine_.query_snapshot();

    if (load_history_.size() >= kMaxHistorySamples) {
        load_history_.pop_front();
    }
    load_history_.push_back(snap_.memory_load_percent);

    tray_.update(snap_.memory_load_percent, config_.auto_ram_percent_threshold, make_tray_tooltip());

    const bool auto_cleaned = evaluate_auto_clean();

    if (!auto_cleaned && is_ui_active()) {
        if (view_ == ViewMode::Dashboard) {
            refresh_top_processes();
            rebuild_layout();
        }
        sync_animation_targets(false);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

bool MainWindow::evaluate_auto_clean() {
    if (!config_.auto_clean_enabled) {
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

    if (config_.pause_in_fullscreen && MemoryEngine::is_fullscreen_app_active()) {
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
        execute_clean(opts, hit_standby_bug ? L"Automatic Standby Clean" : L"Automatic Memory Clean");
        return true;
    }
    return false;
}

CleanOptions MainWindow::make_safe_options() const noexcept {
    return MemoryEngine::safe_preset(config_.deep_clean.low_priority_standby_only);
}

void MainWindow::execute_clean(const CleanOptions& opts, const wchar_t* tag) {
    const CleanReport rep = engine_.run_clean(opts);
    snap_ = engine_.query_snapshot();
    tray_.update(snap_.memory_load_percent, config_.auto_ram_percent_threshold, make_tray_tooltip());
    status_is_alert_ = (rep.steps_failed > 0);

    const uint64_t gained = (rep.avail_delta_bytes > 0)
        ? static_cast<uint64_t>(rep.avail_delta_bytes)
        : 0ULL;
    session_reclaimed_bytes_ += gained;
    ++session_clean_count_;
    config_.lifetime_reclaimed_bytes += gained;
    ++config_.lifetime_clean_count;
    save_config(ini_path_, config_);

    if (rep.steps_failed == 0) {
        if (rep.processes_skipped > 0) {
            status_line_ = std::format(
                L"{}: Available {}, Standby {} ({} protected) in {} ms",
                tag,
                MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
                MemoryEngine::format_signed_mb(rep.standby_delta_bytes),
                rep.processes_skipped,
                rep.elapsed_ms
            );
        } else {
            status_line_ = std::format(
                L"{}: Available {}, Standby {} in {} ms",
                tag,
                MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
                MemoryEngine::format_signed_mb(rep.standby_delta_bytes),
                rep.elapsed_ms
            );
        }
    } else {
        status_line_ = std::format(
            L"{}: Available {} ({} succeeded, {} failed in {} ms)",
            tag,
            MemoryEngine::format_signed_mb(rep.avail_delta_bytes),
            rep.steps_succeeded,
            rep.steps_failed,
            rep.elapsed_ms
        );
    }

    if (is_ui_active()) {
        if (view_ == ViewMode::Dashboard) {
            refresh_top_processes();
            rebuild_layout();
        }
        sync_animation_targets(false);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void MainWindow::handle_trim_process(size_t index) {
    if (index >= top_processes_.size()) {
        return;
    }
    const auto target = top_processes_[index];
    int64_t reclaimed = 0;
    if (engine_.trim_process(target.pid, &reclaimed)) {
        const uint64_t gained = (reclaimed > 0) ? static_cast<uint64_t>(reclaimed) : 0ULL;
        session_reclaimed_bytes_ += gained;
        ++session_clean_count_;
        config_.lifetime_reclaimed_bytes += gained;
        ++config_.lifetime_clean_count;
        save_config(ini_path_, config_);

        snap_ = engine_.query_snapshot();
        tray_.update(snap_.memory_load_percent, config_.auto_ram_percent_threshold, make_tray_tooltip());
        status_is_alert_ = false;
        status_line_ = std::format(
            L"Trimmed {}: Working Set {} ({} reclaimed)",
            target.name,
            MemoryEngine::format_signed_mb(-reclaimed),
            MemoryEngine::format_bytes(gained)
        );
    } else {
        status_is_alert_ = true;
        status_line_ = std::format(L"Could not trim {} (protected system process).", target.name);
    }

    refresh_top_processes();
    rebuild_layout();
    sync_animation_targets(false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::handle_toggle_protect_process(size_t index) {
    if (index >= top_processes_.size()) {
        return;
    }
    const std::wstring name = top_processes_[index].name;
    if (is_process_excluded(config_, name)) {
        remove_excluded_process(config_, name);
        status_is_alert_ = false;
        status_line_ = std::format(L"Removed {} from Deep Clean exclusions.", name);
    } else {
        add_excluded_process(config_, name);
        status_is_alert_ = false;
        status_line_ = std::format(L"Protected {} from Deep Clean working-set trimming.", name);
    }
    save_config(ini_path_, config_);
    rebuild_layout();
    sync_animation_targets(false);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void MainWindow::handle_remove_exclusion_chip(size_t index) {
    if (index >= config_.deep_clean.excluded_processes.size()) {
        return;
    }
    const std::wstring removed = config_.deep_clean.excluded_processes[index];
    config_.deep_clean.excluded_processes.erase(
        config_.deep_clean.excluded_processes.begin() + static_cast<std::ptrdiff_t>(index)
    );
    save_config(ini_path_, config_);
    status_is_alert_ = false;
    status_line_ = std::format(L"Removed {} from Deep Clean exclusions.", removed);
    rebuild_layout();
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
        status_line_ = L"Hold Control, Alt, or Shift together with a key.";
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }

    UnregisterHotKey(hwnd_, kHotkeyId);
    const uint32_t new_vk = static_cast<uint32_t>(vk);
    if (RegisterHotKey(hwnd_, kHotkeyId, mods, new_vk)) {
        config_.hotkey_modifiers = mods;
        config_.hotkey_vk = new_vk;
        save_config(ini_path_, config_);
        capturing_hotkey_ = false;
        status_is_alert_ = false;
        status_line_ = std::format(L"Global Shortcut updated to {}", format_hotkey(mods, new_vk));
    } else {
        RegisterHotKey(hwnd_, kHotkeyId, config_.hotkey_modifiers, config_.hotkey_vk);
        capturing_hotkey_ = false;
        status_is_alert_ = true;
        status_line_ = L"That shortcut is already reserved by Windows or another app.";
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
    update_installing_ = true;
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
            switch_view(view_ == ViewMode::About ? ViewMode::Dashboard : ViewMode::About);
            return;
        case ControlId::BtnSettingsToggle:
            switch_view(view_ == ViewMode::Settings ? ViewMode::Dashboard : ViewMode::Settings);
            return;
        case ControlId::BtnBackDashboard:
            switch_view(ViewMode::Dashboard);
            return;
        case ControlId::BtnOpenGitHub: {
            const std::wstring url = L"https://github.com/" + config_.update_repo;
            ShellExecuteW(hwnd_, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            return;
        }
        case ControlId::BtnMinimize:
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            hovered_id_ = ControlId::None;
            pressed_id_ = ControlId::None;
            mouse_tracked_ = false;
            hover_anim_.clear();
            press_anim_.clear();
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
            execute_clean(make_safe_options(), L"Safe Clean");
            break;
        case ControlId::BtnDeepClean:
            execute_clean(config_.deep_clean, L"Deep Clean");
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
        case ControlId::BtnProcProtect0:
            handle_toggle_protect_process(0);
            return;
        case ControlId::BtnProcProtect1:
            handle_toggle_protect_process(1);
            return;
        case ControlId::BtnProcProtect2:
            handle_toggle_protect_process(2);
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
            config_.auto_ram_percent_threshold = step_clamp_u32(config_.auto_ram_percent_threshold, -5, 50, 95);
            tray_.update(snap_.memory_load_percent, config_.auto_ram_percent_threshold, make_tray_tooltip());
            config_dirty = true;
            break;
        case ControlId::BtnStepRamPlus:
            config_.auto_ram_percent_threshold = step_clamp_u32(config_.auto_ram_percent_threshold, 5, 50, 95);
            tray_.update(snap_.memory_load_percent, config_.auto_ram_percent_threshold, make_tray_tooltip());
            config_dirty = true;
            break;
        case ControlId::BtnStepStandbyMinus:
            config_.auto_standby_mb_threshold = step_clamp_u32(config_.auto_standby_mb_threshold, -512, 512, 32768);
            config_dirty = true;
            break;
        case ControlId::BtnStepStandbyPlus:
            config_.auto_standby_mb_threshold = step_clamp_u32(config_.auto_standby_mb_threshold, 512, 512, 32768);
            config_dirty = true;
            break;
        case ControlId::BtnStepFreeMinus:
            config_.auto_free_mb_floor = step_clamp_u32(config_.auto_free_mb_floor, -256, 256, 16384);
            config_dirty = true;
            break;
        case ControlId::BtnStepFreePlus:
            config_.auto_free_mb_floor = step_clamp_u32(config_.auto_free_mb_floor, 256, 256, 16384);
            config_dirty = true;
            break;
        case ControlId::BtnStepCooldownMinus:
            config_.auto_cooldown_seconds = step_clamp_u32(config_.auto_cooldown_seconds, -15, 15, 1800);
            config_dirty = true;
            break;
        case ControlId::BtnStepCooldownPlus:
            config_.auto_cooldown_seconds = step_clamp_u32(config_.auto_cooldown_seconds, 15, 15, 1800);
            config_dirty = true;
            break;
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
                status_line_ = target
                    ? L"Registered elevated Windows startup task (no UAC prompt)."
                    : L"Removed Windows startup task.";
            } else {
                status_is_alert_ = true;
                status_line_ = err.empty() ? L"Failed to update Windows startup task." : err;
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
                ? L"Press new shortcut (Control/Alt/Shift + Key), or Escape to cancel."
                : std::format(
                      L"Global Shortcut: {}",
                      format_hotkey(config_.hotkey_modifiers, config_.hotkey_vk)
                  );
            rebuild_layout();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        case ControlId::BtnClearExclusions:
            config_.deep_clean.excluded_processes.clear();
            status_is_alert_ = false;
            status_line_ = L"Cleared all Deep Clean process exclusions.";
            config_dirty = true;
            break;
        case ControlId::BtnExclChip0:
            handle_remove_exclusion_chip(0);
            return;
        case ControlId::BtnExclChip1:
            handle_remove_exclusion_chip(1);
            return;
        case ControlId::BtnExclChip2:
            handle_remove_exclusion_chip(2);
            return;
        case ControlId::BtnExclChip3:
            handle_remove_exclusion_chip(3);
            return;
        case ControlId::BtnExclChip4:
            handle_remove_exclusion_chip(4);
            return;
        case ControlId::BtnExclChip5:
            handle_remove_exclusion_chip(5);
            return;
        case ControlId::BtnResetStats:
            config_.lifetime_reclaimed_bytes = 0;
            config_.lifetime_clean_count = 0;
            session_reclaimed_bytes_ = 0;
            session_clean_count_ = 0;
            status_is_alert_ = false;
            status_line_ = L"Reset session and lifetime reclaimed memory counters.";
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
            solid_brush_->SetColor(rgba(68, 78, 98, 1.0f));
            const float outer_r = dwm_rounded_ ? 0.0f : rf(sx(12));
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

        const auto pt_px = [&](float pt) -> float {
            return pt * static_cast<float>(dpi_) / 72.0f;
        };

        const int pad = sx(20);
        const D2D1_COLOR_F col_text = rgba(246, 249, 254, 1.0f);
        const D2D1_COLOR_F col_sub = rgba(200, 210, 226, 1.0f);
        const D2D1_COLOR_F col_ok = rgba(70, 214, 142, 1.0f);
        const D2D1_COLOR_F col_warn = rgba(244, 182, 68, 1.0f);
        const D2D1_COLOR_F col_accent = accent_color_;

        // Brand logo + title + interactive highlight pill (top-left).
        const float logo_ht = std::max(
            get_anim_value(hover_anim_, ControlId::BtnLogoAbout, 0.0f),
            view_ == ViewMode::About ? 1.0f : 0.0f
        );
        const D2D1_RECT_F brand_rc = D2D1::RectF(rf(pad), rf(sx(14)), rf(pad + sx(226)), rf(sx(60)));
        if (logo_ht > 0.01f) {
            fill_box(
                dc_rt_.Get(),
                brand_rc,
                rf(sx(12)),
                rgba(46, 56, 76, (mica_enabled_ ? 0.65f : 0.85f) * logo_ht),
                D2D1::ColorF(col_accent.r, col_accent.g, col_accent.b, 0.45f * logo_ht)
            );
        }

        const float logo_sz = rf(sx(40));
        draw_rambai_logo(
            dc_rt_.Get(),
            solid_brush_.Get(),
            rf(pad + sx(4)),
            rf(sx(17)),
            logo_sz,
            logo_ht,
            col_accent
        );

        draw_text(
            dc_rt_.Get(),
            kAppName,
            pt_px(13.5f),
            DWRITE_FONT_WEIGHT_BOLD,
            D2D1::RectF(rf(pad + sx(52)), rf(sx(16)), rf(pad + sx(222)), rf(sx(38))),
            col_text,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );

        const std::wstring brand_sub = (view_ == ViewMode::About)
            ? std::format(L"Version {}  •  Click to Return", kAppVersionW)
            : std::format(L"Version {}  •  About RamBai", kAppVersionW);
        draw_text(
            dc_rt_.Get(),
            brand_sub,
            pt_px(8.5f),
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            D2D1::RectF(rf(pad + sx(52)), rf(sx(38)), rf(pad + sx(222)), rf(sx(56))),
            lerp_color(col_sub, col_accent, logo_ht),
            DWRITE_TEXT_ALIGNMENT_LEADING
        );

        // Privilege capsule pill (same 28px height and y=23..51 band as Settings and window controls).
        const bool ready = engine_.is_elevated() && engine_.has_profile_priv();
        const D2D1_COLOR_F badge_col = ready ? col_ok : col_warn;
        const int priv_r_x = w - pad - sx(30) * 2 - sx(6) - sx(8) - sx(66) - sx(8);
        const int priv_l_x = priv_r_x - sx(98);
        const D2D1_RECT_F priv_rc = D2D1::RectF(
            rf(priv_l_x),
            rf(sx(23)),
            rf(priv_r_x),
            rf(sx(51))
        );
        fill_box(
            dc_rt_.Get(),
            priv_rc,
            (priv_rc.bottom - priv_rc.top) * 0.5f,
            D2D1::ColorF(badge_col.r, badge_col.g, badge_col.b, 0.16f),
            D2D1::ColorF(badge_col.r, badge_col.g, badge_col.b, 0.58f)
        );
        draw_text(
            dc_rt_.Get(),
            ready ? L"Administrator" : L"Limited Access",
            pt_px(8.0f),
            DWRITE_FONT_WEIGHT_SEMI_BOLD,
            priv_rc,
            badge_col,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );

        if (view_ == ViewMode::About) {
            paint_about(dc_rt_.Get(), w);
        } else if (view_ == ViewMode::Settings) {
            paint_settings(dc_rt_.Get(), w);
        } else {
            paint_dashboard(dc_rt_.Get(), w);
        }

        // Render interactive controls with smooth hover, press, and toggle interpolation.
        const D2D1_COLOR_F col_card_border = rgba(255, 255, 255, 0.14f);
        const D2D1_COLOR_F col_accent_hover = accent_hover_color_;
        const D2D1_COLOR_F col_btn = rgba(44, 51, 66, mica_enabled_ ? 0.88f : 0.96f);
        const D2D1_COLOR_F col_btn_hover = rgba(58, 67, 86, 0.96f);
        const D2D1_COLOR_F col_danger = rgba(214, 58, 64, 0.96f);

        for (const auto& item : items_) {
            if (item.kind == ItemKind::BrandLogo) {
                continue;
            }
            const float ht = get_anim_value(hover_anim_, item.id, (item.id == hovered_id_) ? 1.0f : 0.0f);
            const float pt = get_anim_value(press_anim_, item.id, (item.id == pressed_id_) ? 1.0f : 0.0f);
            const D2D1_RECT_F r = to_d2d_rect(item.rect);

            if (item.kind == ItemKind::WindowControl) {
                if (ht > 0.01f) {
                    D2D1_COLOR_F fill = item.is_danger_hover ? col_danger : col_btn_hover;
                    fill = scale_rgb(fill, 1.0f - 0.12f * pt);
                    fill.a *= ht;
                    fill_box(dc_rt_.Get(), r, rf(sx(8)), fill, fill, 0.0f);
                }
                solid_brush_->SetColor(lerp_color(col_sub, rgba(255, 255, 255, 1.0f), ht));
                const float cx = (r.left + r.right) * 0.5f;
                const float cy = (r.top + r.bottom) * 0.5f;
                const float d = rf(sx(4));
                if (item.id == ControlId::BtnMinimize) {
                    dc_rt_->DrawLine(D2D1::Point2F(cx - d, cy), D2D1::Point2F(cx + d, cy), solid_brush_.Get(), 1.5f, round_stroke_.Get());
                } else {
                    dc_rt_->DrawLine(D2D1::Point2F(cx - d, cy - d), D2D1::Point2F(cx + d, cy + d), solid_brush_.Get(), 1.5f, round_stroke_.Get());
                    dc_rt_->DrawLine(D2D1::Point2F(cx + d, cy - d), D2D1::Point2F(cx - d, cy + d), solid_brush_.Get(), 1.5f, round_stroke_.Get());
                }
            } else if (item.kind == ItemKind::Button || item.kind == ItemKind::CompactButton) {
                const bool compact = (item.kind == ItemKind::CompactButton);
                const D2D1_COLOR_F base_fill = item.is_primary ? col_accent : col_btn;
                const D2D1_COLOR_F target_fill = item.is_primary
                    ? col_accent_hover
                    : (item.is_danger_hover ? col_danger : col_btn_hover);
                D2D1_COLOR_F fill = lerp_color(base_fill, target_fill, ht);
                fill = scale_rgb(fill, 1.0f - 0.10f * pt);
                const D2D1_COLOR_F border = item.is_primary
                    ? rgba(255, 255, 255, 0.28f)
                    : lerp_color(col_card_border, rgba(255, 255, 255, 0.24f), ht);
                fill_box(dc_rt_.Get(), r, rf(sx(compact ? 8 : 11)), fill, border);
                draw_text(
                    dc_rt_.Get(),
                    item.label,
                    pt_px(compact ? 8.2f : 9.5f),
                    DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    r,
                    col_text,
                    DWRITE_TEXT_ALIGNMENT_CENTER
                );
            } else if (item.kind == ItemKind::Chip) {
                const D2D1_COLOR_F base_fill = D2D1::ColorF(col_accent.r, col_accent.g, col_accent.b, 0.18f);
                const D2D1_COLOR_F hot_fill = rgba(188, 56, 64, 0.85f);
                const D2D1_COLOR_F base_border = D2D1::ColorF(col_accent.r, col_accent.g, col_accent.b, 0.55f);
                const D2D1_COLOR_F hot_border = rgba(244, 112, 118, 0.9f);
                D2D1_COLOR_F fill = scale_rgb(lerp_color(base_fill, hot_fill, ht), 1.0f - 0.10f * pt);
                fill_box(dc_rt_.Get(), r, (r.bottom - r.top) * 0.5f, fill, lerp_color(base_border, hot_border, ht));
                draw_text(
                    dc_rt_.Get(),
                    item.label,
                    pt_px(8.0f),
                    DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    D2D1::RectF(r.left + rf(sx(8)), r.top, r.right - rf(sx(8)), r.bottom),
                    col_text,
                    DWRITE_TEXT_ALIGNMENT_CENTER
                );
            } else if (item.kind == ItemKind::Checkbox) {
                const float ct = get_anim_value(toggle_anim_, item.id, item.checked ? 1.0f : 0.0f);
                const float box = rf(sx(16));
                const float by = r.top + ((r.bottom - r.top) - box) * 0.5f;
                const D2D1_RECT_F br = D2D1::RectF(r.left, by, r.left + box, by + box);
                const D2D1_COLOR_F box_fill = lerp_color(rgba(20, 24, 34, 0.85f), col_accent, ct);
                const D2D1_COLOR_F box_border = lerp_color(rgba(255, 255, 255, 0.34f), col_accent, std::max(ht, ct));
                fill_box(dc_rt_.Get(), br, rf(sx(5)), box_fill, box_border);
                if (ct > 0.05f) {
                    solid_brush_->SetColor(rgba(255, 255, 255, ct));
                    const float sw = std::max(1.8f, rf(sx(2)) * 0.9f);
                    const D2D1_POINT_2F p0 = D2D1::Point2F(br.left + box * 0.22f, br.top + box * 0.52f);
                    const D2D1_POINT_2F p1 = D2D1::Point2F(br.left + box * 0.43f, br.top + box * 0.74f);
                    const D2D1_POINT_2F p2 = D2D1::Point2F(br.left + box * 0.80f, br.top + box * 0.28f);
                    dc_rt_->DrawLine(p0, p1, solid_brush_.Get(), sw, round_stroke_.Get());
                    dc_rt_->DrawLine(p1, p2, solid_brush_.Get(), sw, round_stroke_.Get());
                }
                draw_text(
                    dc_rt_.Get(),
                    item.label,
                    pt_px(9.3f),
                    DWRITE_FONT_WEIGHT_NORMAL,
                    D2D1::RectF(br.right + rf(sx(9)), r.top, r.right, r.bottom),
                    lerp_color(rgba(232, 238, 248, 1.0f), col_text, ht),
                    DWRITE_TEXT_ALIGNMENT_LEADING
                );
            } else if (item.kind == ItemKind::Toggle) {
                const float tt = get_anim_value(toggle_anim_, item.id, item.checked ? 1.0f : 0.0f);
                const float tw = rf(sx(34));
                const float th = rf(sx(18));
                const float ty = r.top + ((r.bottom - r.top) - th) * 0.5f;
                const D2D1_RECT_F tr = D2D1::RectF(r.left, ty, r.left + tw, ty + th);
                const D2D1_COLOR_F track_fill = lerp_color(rgba(46, 54, 70, 0.90f), col_accent, tt);
                const D2D1_COLOR_F track_border = lerp_color(rgba(255, 255, 255, 0.30f), col_accent, std::max(ht, tt));
                fill_box(dc_rt_.Get(), tr, th * 0.5f, track_fill, track_border);

                const float knob_r = (th - rf(sx(5))) * 0.5f;
                const float kx_off = tr.left + rf(sx(3)) + knob_r;
                const float kx_on = tr.right - rf(sx(3)) - knob_r;
                const float kx = kx_off + (kx_on - kx_off) * tt;
                const float ky = (tr.top + tr.bottom) * 0.5f;
                solid_brush_->SetColor(rgba(248, 250, 255, 1.0f));
                dc_rt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(kx, ky), knob_r, knob_r), solid_brush_.Get());

                draw_text(
                    dc_rt_.Get(),
                    item.label,
                    pt_px(9.1f),
                    DWRITE_FONT_WEIGHT_SEMI_BOLD,
                    D2D1::RectF(tr.right + rf(sx(9)), r.top, r.right, r.bottom),
                    lerp_color(rgba(236, 241, 250, 1.0f), col_text, ht),
                    DWRITE_TEXT_ALIGNMENT_LEADING
                );
            }
        }

        if (dc_rt_->EndDraw() == D2DERR_RECREATE_TARGET) {
            clip_layer_.Reset();
            clip_layer_.Reset();
            solid_brush_.Reset();
            dc_rt_.Reset();
        }
    }

    BitBlt(hdc, 0, 0, w, h, back_dc_, 0, 0, SRCCOPY);
}

void MainWindow::paint_status_bar(ID2D1RenderTarget* rt, int w) {
    const auto pt_px = [&](float pt) -> float {
        return pt * static_cast<float>(dpi_) / 72.0f;
    };
    const int pad = sx(20);
    const D2D1_COLOR_F col_sub = rgba(202, 212, 228, 1.0f);
    const D2D1_COLOR_F col_ok = rgba(70, 214, 142, 1.0f);
    const D2D1_COLOR_F col_warn = rgba(244, 182, 68, 1.0f);

    const float foot_y = rf(sx(638));
    const float foot_h = rf(sx(20));
    const float sdot_r = rf(sx(7)) * 0.5f;
    solid_brush_->SetColor(status_is_alert_ ? col_warn : col_ok);
    rt->FillEllipse(
        D2D1::Ellipse(D2D1::Point2F(rf(pad) + sdot_r + 1.0f, foot_y + foot_h * 0.5f), sdot_r, sdot_r),
        solid_brush_.Get()
    );
    draw_text(
        rt,
        status_line_,
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(rf(pad + sx(14)), foot_y, rf(w - pad), foot_y + foot_h),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
}

void MainWindow::paint_dashboard(ID2D1RenderTarget* rt, int w) {
    const auto pt_px = [&](float pt) -> float {
        return pt * static_cast<float>(dpi_) / 72.0f;
    };

    const int pad = sx(20);
    const float card_r = rf(sx(14));
    const D2D1_COLOR_F col_card = rgba(26, 30, 40, mica_enabled_ ? 0.86f : 0.96f);
    const D2D1_COLOR_F col_card_border = rgba(255, 255, 255, 0.13f);
    const D2D1_COLOR_F col_text = rgba(246, 249, 254, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(202, 212, 228, 1.0f);
    const D2D1_COLOR_F col_active = accent_color_;
    const D2D1_COLOR_F col_modified = rgba(242, 180, 64, 1.0f);
    const D2D1_COLOR_F col_standby = rgba(52, 206, 190, 1.0f);
    const D2D1_COLOR_F col_free_dot = rgba(124, 138, 162, 1.0f);
    const D2D1_COLOR_F col_track = rgba(16, 20, 28, 0.92f);
    const D2D1_COLOR_F col_warn = rgba(244, 182, 68, 1.0f);

    const float in_pad = rf(sx(16));
    const float card_in_w = rf(w - pad * 2) - in_pad * 2.0f;
    const float col_gap = rf(sx(14));
    const float col_w = (card_in_w - col_gap) * 0.5f;

    // Hero telemetry card.
    const D2D1_RECT_F hero = D2D1::RectF(rf(pad), rf(sx(68)), rf(w - pad), rf(sx(230)));
    fill_box(rt, hero, card_r, col_card, col_card_border);

    // Circular memory ring gauge.
    const float ring_r = rf(sx(38));
    const float ring_cx = hero.left + rf(sx(58));
    const float ring_cy = hero.top + rf(sx(56));
    const float ring_thick = rf(sx(7));

    solid_brush_->SetColor(col_track);
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(ring_cx, ring_cy), ring_r, ring_r), solid_brush_.Get(), ring_thick);

    const uint32_t crit_thresh = std::clamp<uint32_t>(config_.auto_ram_percent_threshold, 50, 99);
    const uint32_t warn_thresh = (crit_thresh > 15) ? (crit_thresh - 15) : 35;

    D2D1_COLOR_F ring_col = col_active;
    if (snap_.memory_load_percent >= crit_thresh) {
        ring_col = rgba(232, 78, 84, 1.0f);
    } else if (snap_.memory_load_percent >= warn_thresh) {
        ring_col = col_warn;
    }
    draw_gauge_arc(
        d2d_factory_.Get(),
        rt,
        solid_brush_.Get(),
        round_stroke_.Get(),
        ring_cx,
        ring_cy,
        ring_r,
        ring_thick,
        anim_load_percent_,
        ring_col
    );

    const uint32_t display_pct = static_cast<uint32_t>(std::lround(std::clamp(anim_load_percent_, 0.0f, 100.0f)));
    draw_text(
        rt,
        std::format(L"{}%", display_pct),
        pt_px(16.5f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(ring_cx - ring_r, ring_cy - rf(sx(20)), ring_cx + ring_r, ring_cy + rf(sx(4))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_CENTER
    );
    draw_text(
        rt,
        L"Memory",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(ring_cx - ring_r, ring_cy + rf(sx(4)), ring_cx + ring_r, ring_cy + rf(sx(20))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_CENTER
    );

    // Physical memory metrics + 60-second sparkline (right of gauge).
    const float info_x = hero.left + rf(sx(116));
    const float spark_w = rf(sx(112));
    const float spark_r = hero.right - in_pad;
    const float spark_l = spark_r - spark_w;
    const float info_r = spark_l - rf(sx(10));

    const uint64_t used_phys =
        (snap_.total_phys_bytes >= snap_.avail_phys_bytes)
            ? (snap_.total_phys_bytes - snap_.avail_phys_bytes)
            : 0;

    draw_text(
        rt,
        std::format(
            L"{} of {} Used",
            MemoryEngine::format_bytes(used_phys),
            MemoryEngine::format_bytes(snap_.total_phys_bytes)
        ),
        pt_px(11.5f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(info_x, hero.top + rf(sx(16)), info_r, hero.top + rf(sx(38))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_text(
        rt,
        std::format(L"Available: {}", MemoryEngine::format_bytes(snap_.avail_phys_bytes)),
        pt_px(9.0f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(info_x, hero.top + rf(sx(40)), info_r, hero.top + rf(sx(58))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring cache_str = snap_.has_file_cache
        ? std::format(L"File Cache: {}", MemoryEngine::format_bytes(snap_.file_cache_bytes))
        : L"File Cache: Unavailable";
    draw_text(
        rt,
        cache_str,
        pt_px(9.0f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(info_x, hero.top + rf(sx(59)), info_r, hero.top + rf(sx(77))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_text(
        rt,
        std::format(
            L"Reclaimed: {} session ({} total)",
            MemoryEngine::format_bytes(session_reclaimed_bytes_),
            MemoryEngine::format_bytes(config_.lifetime_reclaimed_bytes)
        ),
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(info_x, hero.top + rf(sx(78)), spark_r, hero.top + rf(sx(96))),
        col_standby,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_sparkline(
        d2d_factory_.Get(),
        rt,
        solid_brush_.Get(),
        round_stroke_.Get(),
        D2D1::RectF(spark_l, hero.top + rf(sx(16)), spark_r, hero.top + rf(sx(72))),
        rf(sx(8)),
        load_history_,
        ring_col
    );

    // Segmented kernel memory pill bar (unified 16px inner padding + smooth ratio animation).
    const D2D1_RECT_F bar_rc = D2D1::RectF(
        hero.left + in_pad,
        hero.top + rf(sx(106)),
        hero.right - in_pad,
        hero.top + rf(sx(116))
    );
    const float bar_r = (bar_rc.bottom - bar_rc.top) * 0.5f;
    fill_box(rt, bar_rc, bar_r, col_track, rgba(255, 255, 255, 0.08f), 1.0f);

    if (snap_.total_phys_bytes > 0) {
        ComPtr<ID2D1RoundedRectangleGeometry> bar_geom;
        if (!clip_layer_) {
            rt->CreateLayer(nullptr, &clip_layer_);
        }
        if (clip_layer_ &&
            SUCCEEDED(d2d_factory_->CreateRoundedRectangleGeometry(D2D1::RoundedRect(bar_rc, bar_r, bar_r), &bar_geom))) {
            rt->PushLayer(D2D1::LayerParameters(bar_rc, bar_geom.Get()), clip_layer_.Get());
            float bx = bar_rc.left;
            const float bar_w = bar_rc.right - bar_rc.left;
            const auto draw_seg = [&](float ratio, D2D1_COLOR_F col) {
                const float seg_w = ratio * bar_w;
                const float max_w = std::max(0.0f, bar_rc.right - bx);
                const float sw = std::clamp(seg_w, 0.0f, max_w);
                if (sw <= 0.25f) {
                    return;
                }
                solid_brush_->SetColor(col);
                rt->FillRectangle(D2D1::RectF(bx, bar_rc.top, bx + sw, bar_rc.bottom), solid_brush_.Get());
                bx += sw;
            };
            draw_seg(anim_active_ratio_, col_active);
            draw_seg(anim_modified_ratio_, col_modified);
            draw_seg(anim_standby_ratio_, col_standby);
            rt->PopLayer();
        }
    }

    // 2x2 Kernel legend aligned to the shared 2-column grid.
    const float leg_x0 = hero.left + in_pad;
    const float leg_x1 = leg_x0 + col_w + col_gap;
    const float leg_y0 = hero.top + rf(sx(123));
    const float leg_y1 = hero.top + rf(sx(141));
    const float dot_r = rf(sx(4));

    const auto draw_legend = [&](float lx, float ly, float rx, D2D1_COLOR_F dot, const std::wstring& txt) {
        solid_brush_->SetColor(dot);
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(lx + dot_r, ly + rf(sx(8))), dot_r, dot_r), solid_brush_.Get());
        draw_text(
            rt,
            txt,
            pt_px(8.5f),
            DWRITE_FONT_WEIGHT_NORMAL,
            D2D1::RectF(lx + dot_r * 2.0f + rf(sx(7)), ly, rx, ly + rf(sx(16))),
            col_sub,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );
    };

    draw_legend(leg_x0, leg_y0, leg_x0 + col_w, col_active,
                L"Active Memory: " + MemoryEngine::format_bytes(snap_.active_bytes));
    draw_legend(leg_x1, leg_y0, hero.right - in_pad, col_standby,
                L"Standby Memory: " + MemoryEngine::format_bytes(snap_.standby_bytes));
    draw_legend(leg_x0, leg_y1, leg_x0 + col_w, col_modified,
                L"Modified Memory: " + MemoryEngine::format_bytes(snap_.modified_bytes));
    draw_legend(leg_x1, leg_y1, hero.right - in_pad, col_free_dot,
                L"Free and Zeroed: " + MemoryEngine::format_bytes(snap_.free_zero_bytes));

    // Top Memory Processes card.
    const D2D1_RECT_F proc_card = D2D1::RectF(rf(pad), rf(sx(290)), rf(w - pad), rf(sx(402)));
    fill_box(rt, proc_card, card_r, col_card, col_card_border);

    const std::wstring proc_hdr = config_.deep_clean.excluded_processes.empty()
        ? L"TOP MEMORY PROCESSES"
        : std::format(L"TOP MEMORY PROCESSES  ({} PROTECTED)", config_.deep_clean.excluded_processes.size());
    draw_text(
        rt,
        proc_hdr,
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(proc_card.left + in_pad, proc_card.top + rf(sx(10)), proc_card.right - in_pad, proc_card.top + rf(sx(26))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    if (top_processes_.empty()) {
        draw_text(
            rt,
            L"Process working set list unavailable.",
            pt_px(8.8f),
            DWRITE_FONT_WEIGHT_NORMAL,
            D2D1::RectF(proc_card.left + in_pad, proc_card.top + rf(sx(34)), proc_card.right - in_pad, proc_card.bottom - rf(sx(10))),
            col_sub,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );
    } else {
        const float px_left = proc_card.left + in_pad;
        const float px_mem_r = proc_card.right - in_pad - rf(sx(132));
        const float px_name_r = px_mem_r - rf(sx(72));
        const int py0 = sx(321);
        const int pstep = sx(26);

        for (size_t i = 0; i < top_processes_.size() && i < kMaxTopProcesses; ++i) {
            const float y0 = rf(py0 + static_cast<int>(i) * pstep);
            const float y1 = y0 + rf(sx(21));
            draw_text(
                rt,
                top_processes_[i].name,
                pt_px(9.0f),
                DWRITE_FONT_WEIGHT_SEMI_BOLD,
                D2D1::RectF(px_left, y0, px_name_r, y1),
                col_text,
                DWRITE_TEXT_ALIGNMENT_LEADING
            );
            draw_text(
                rt,
                MemoryEngine::format_bytes(top_processes_[i].working_set_bytes),
                pt_px(8.8f),
                DWRITE_FONT_WEIGHT_NORMAL,
                D2D1::RectF(px_name_r + rf(sx(4)), y0, px_mem_r, y1),
                col_sub,
                DWRITE_TEXT_ALIGNMENT_TRAILING
            );
        }
    }

    // Deep Clean Targets card.
    const D2D1_RECT_F deep_card = D2D1::RectF(rf(pad), rf(sx(412)), rf(w - pad), rf(sx(524)));
    fill_box(rt, deep_card, card_r, col_card, col_card_border);
    draw_text(
        rt,
        L"DEEP CLEAN TARGETS",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(deep_card.left + in_pad, deep_card.top + rf(sx(10)), deep_card.right - in_pad, deep_card.top + rf(sx(26))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Smart Auto-Clean card.
    const D2D1_RECT_F auto_card = D2D1::RectF(rf(pad), rf(sx(534)), rf(w - pad), rf(sx(630)));
    fill_box(rt, auto_card, card_r, col_card, col_card_border);

    const std::wstring thresh_str = std::format(
        L"Triggers at {}% Memory or {} MB Standby  •  {} seconds cooldown",
        config_.auto_ram_percent_threshold,
        config_.auto_standby_mb_threshold,
        config_.auto_cooldown_seconds
    );
    draw_text(
        rt,
        thresh_str,
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(auto_card.left + in_pad, rf(sx(571)), auto_card.right - in_pad, rf(sx(589))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_text(
        rt,
        L"Automatic Updates",
        pt_px(8.5f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(auto_card.left + in_pad, rf(sx(595)), auto_card.left + rf(sx(176)), rf(sx(621))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    paint_status_bar(rt, w);
}

void MainWindow::paint_settings(ID2D1RenderTarget* rt, int w) {
    const auto pt_px = [&](float pt) -> float {
        return pt * static_cast<float>(dpi_) / 72.0f;
    };

    const int pad = sx(20);
    const float card_r = rf(sx(14));
    const D2D1_COLOR_F col_card = rgba(26, 30, 40, mica_enabled_ ? 0.88f : 0.97f);
    const D2D1_COLOR_F col_card_border = rgba(255, 255, 255, 0.14f);
    const D2D1_COLOR_F col_text = rgba(246, 249, 254, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(206, 216, 232, 1.0f);
    const D2D1_COLOR_F col_accent = accent_color_;

    const float in_l = rf(pad + sx(16));
    const float in_r = rf(w - pad - sx(16));

    // Card 1: Smart Auto-Clean Thresholds.
    const D2D1_RECT_F thresh_card = D2D1::RectF(rf(pad), rf(sx(68)), rf(w - pad), rf(sx(206)));
    fill_box(rt, thresh_card, card_r, col_card, col_card_border);
    draw_text(
        rt,
        L"SMART AUTO-CLEAN THRESHOLDS",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(in_l, thresh_card.top + rf(sx(9)), in_r, thresh_card.top + rf(sx(25))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring row_labels[4] = {
        L"Memory Load Trigger",
        L"Standby Memory Trigger",
        L"Free Memory Floor",
        L"Cooldown Between Cleans"
    };
    const std::wstring row_values[4] = {
        std::format(L"{}%", config_.auto_ram_percent_threshold),
        std::format(L"{} MB", config_.auto_standby_mb_threshold),
        std::format(L"{} MB", config_.auto_free_mb_floor),
        std::format(L"{} s", config_.auto_cooldown_seconds)
    };

    const float step_w = rf(sx(26));
    const float val_w = rf(sx(74));
    const float val_r = in_r - step_w;
    const float val_l = val_r - val_w;
    const int row_y0 = sx(94);
    const int row_step = sx(26);

    for (int i = 0; i < 4; ++i) {
        const float y0 = rf(row_y0 + i * row_step);
        const float y1 = y0 + rf(sx(22));
        draw_text(
            rt,
            row_labels[i],
            pt_px(9.2f),
            DWRITE_FONT_WEIGHT_NORMAL,
            D2D1::RectF(in_l, y0, val_l - step_w - rf(sx(8)), y1),
            col_text,
            DWRITE_TEXT_ALIGNMENT_LEADING
        );
        draw_text(
            rt,
            row_values[i],
            pt_px(9.0f),
            DWRITE_FONT_WEIGHT_BOLD,
            D2D1::RectF(val_l, y0, val_r, y1),
            col_accent,
            DWRITE_TEXT_ALIGNMENT_CENTER
        );
    }

    // Card 2: Startup, Behavior & Global Shortcut.
    const D2D1_RECT_F gen_card = D2D1::RectF(rf(pad), rf(sx(214)), rf(w - pad), rf(sx(388)));
    fill_box(rt, gen_card, card_r, col_card, col_card_border);
    draw_text(
        rt,
        L"STARTUP, BEHAVIOR AND GLOBAL SHORTCUT",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(in_l, gen_card.top + rf(sx(9)), in_r, gen_card.top + rf(sx(25))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    draw_text(
        rt,
        L"Global Safe-Clean Shortcut",
        pt_px(9.2f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(in_l, rf(sx(352)), in_r - rf(sx(218)), rf(sx(378))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Card 3: Deep Clean Process Exclusions.
    const D2D1_RECT_F excl_card = D2D1::RectF(rf(pad), rf(sx(396)), rf(w - pad), rf(sx(500)));
    fill_box(rt, excl_card, card_r, col_card, col_card_border);

    const std::wstring excl_hdr = (config_.deep_clean.excluded_processes.size() > kMaxExclusionChips)
        ? std::format(
              L"DEEP CLEAN EXCLUSIONS (+{} MORE IN INI)",
              config_.deep_clean.excluded_processes.size() - kMaxExclusionChips
          )
        : L"DEEP CLEAN PROCESS EXCLUSIONS (CLICK CHIP TO REMOVE)";
    draw_text(
        rt,
        excl_hdr,
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(in_l, excl_card.top + rf(sx(10)), in_r - rf(sx(90)), excl_card.top + rf(sx(26))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    if (config_.deep_clean.excluded_processes.empty()) {
        draw_text(
            rt,
            L"No excluded processes. Use Protect on the Dashboard or edit RamBai.ini.",
            pt_px(8.7f),
            DWRITE_FONT_WEIGHT_NORMAL,
            D2D1::RectF(in_l, rf(sx(434)), in_r, rf(sx(486))),
            col_sub,
            DWRITE_TEXT_ALIGNMENT_LEADING,
            DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
            true
        );
    }

    // Card 4: Reclaimed Memory Statistics.
    const D2D1_RECT_F stat_card = D2D1::RectF(rf(pad), rf(sx(510)), rf(w - pad), rf(sx(578)));
    fill_box(rt, stat_card, card_r, col_card, col_card_border);
    draw_text(
        rt,
        L"RECLAIMED MEMORY STATISTICS",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(in_l, stat_card.top + rf(sx(10)), in_r, stat_card.top + rf(sx(26))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring stats_summary = std::format(
        L"Session: {} ({} cleans)  •  Lifetime: {} ({} cleans)",
        MemoryEngine::format_bytes(session_reclaimed_bytes_),
        session_clean_count_,
        MemoryEngine::format_bytes(config_.lifetime_reclaimed_bytes),
        config_.lifetime_clean_count
    );
    draw_text(
        rt,
        stats_summary,
        pt_px(8.9f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(in_l, rf(sx(538)), in_r - rf(sx(120)), rf(sx(564))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    paint_status_bar(rt, w);
}

void MainWindow::paint_about(ID2D1RenderTarget* rt, int w) {
    const auto pt_px = [&](float pt) -> float {
        return pt * static_cast<float>(dpi_) / 72.0f;
    };

    const int pad = sx(20);
    const float card_r = rf(sx(14));
    const D2D1_COLOR_F col_card = rgba(26, 30, 40, mica_enabled_ ? 0.88f : 0.97f);
    const D2D1_COLOR_F col_card_border = rgba(255, 255, 255, 0.14f);
    const D2D1_COLOR_F col_text = rgba(246, 249, 254, 1.0f);
    const D2D1_COLOR_F col_sub = rgba(206, 216, 232, 1.0f);
    const D2D1_COLOR_F col_accent = accent_color_;

    // Card 1: App identity & creators.
    const D2D1_RECT_F id_card = D2D1::RectF(rf(pad), rf(sx(68)), rf(w - pad), rf(sx(168)));
    fill_box(rt, id_card, card_r, col_card, col_card_border);

    const float big_logo = rf(sx(62));
    draw_rambai_logo(rt, solid_brush_.Get(), id_card.left + rf(sx(18)), id_card.top + rf(sx(19)), big_logo, 1.0f, col_accent);

    const float tx = id_card.left + rf(sx(96));
    const float tr = id_card.right - rf(sx(16));
    draw_text(
        rt,
        L"RamBai — Native Windows Memory Cleaner",
        pt_px(12.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(tx, id_card.top + rf(sx(16)), tr, id_card.top + rf(sx(38))),
        col_text,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_text(
        rt,
        std::format(L"Version {}  •  64-Bit Windows 10 and Windows 11", kAppVersionW),
        pt_px(9.0f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(tx, id_card.top + rf(sx(40)), tr, id_card.top + rf(sx(58))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );
    draw_text(
        rt,
        L"Created by leebayouk and Gemini",
        pt_px(9.5f),
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        D2D1::RectF(tx, id_card.top + rf(sx(63)), tr, id_card.top + rf(sx(83))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    // Card 2: How this application runs.
    const D2D1_RECT_F how_card = D2D1::RectF(rf(pad), rf(sx(180)), rf(w - pad), rf(sx(396)));
    fill_box(rt, how_card, card_r, col_card, col_card_border);

    draw_text(
        rt,
        L"HOW THIS APPLICATION RUNS",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(how_card.left + rf(sx(16)), how_card.top + rf(sx(10)), how_card.right - rf(sx(16)), how_card.top + rf(sx(26))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring how_body =
        L"• Live Kernel Telemetry: Reads Windows memory page lists and system file cache directly from ntdll.dll every second with a 60-second load sparkline.\n"
        L"• Safe Clean: Purges the Standby Page List and combines duplicate physical memory pages without evicting active application working sets.\n"
        L"• Deep Clean and Process Protection: Empties working sets while skipping whitelisted executables and the active foreground application, flushes modified pages, trims system caches, and clears standby memory.\n"
        L"• Smart Auto-Clean and Elevated Startup: Monitors memory pressure automatically, pauses in fullscreen games, and supports UAC-free Task Scheduler logon startup.";

    draw_text(
        rt,
        how_body,
        pt_px(8.9f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(how_card.left + rf(sx(16)), how_card.top + rf(sx(30)), how_card.right - rf(sx(16)), how_card.bottom - rf(sx(10))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );

    // Card 3: What it was made of.
    const D2D1_RECT_F tech_card = D2D1::RectF(rf(pad), rf(sx(408)), rf(w - pad), rf(sx(574)));
    fill_box(rt, tech_card, card_r, col_card, col_card_border);

    draw_text(
        rt,
        L"WHAT IT WAS MADE OF",
        pt_px(8.0f),
        DWRITE_FONT_WEIGHT_BOLD,
        D2D1::RectF(tech_card.left + rf(sx(16)), tech_card.top + rf(sx(10)), tech_card.right - rf(sx(16)), tech_card.top + rf(sx(26))),
        col_accent,
        DWRITE_TEXT_ALIGNMENT_LEADING
    );

    const std::wstring tech_body =
        L"• Core: Native C++20 and Win32 Application Programming Interface with zero external user interface frameworks.\n"
        L"• Graphics: Direct2D vector rendering, DirectWrite typography, live Windows accent synchronization, and native Windows 11 Dark Mica backdrop.\n"
        L"• System and Automation: Windows NT Kernel Memory APIs, Task Scheduler 2.0 COM API, WinHTTP, and SHA-256 verification via Windows Cryptography.";

    draw_text(
        rt,
        tech_body,
        pt_px(8.9f),
        DWRITE_FONT_WEIGHT_NORMAL,
        D2D1::RectF(tech_card.left + rf(sx(16)), tech_card.top + rf(sx(30)), tech_card.right - rf(sx(16)), tech_card.bottom - rf(sx(10))),
        col_sub,
        DWRITE_TEXT_ALIGNMENT_LEADING,
        DWRITE_PARAGRAPH_ALIGNMENT_NEAR,
        true
    );

    paint_status_bar(rt, w);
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
        tray_.create(
            hwnd_,
            d2d_factory_.Get(),
            dwrite_factory_.Get(),
            snap_.memory_load_percent,
            config_.auto_ram_percent_threshold,
            make_tray_tooltip()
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
            msg_taskbar_created_ = RegisterWindowMessageW(L"TaskbarCreated");
            apply_dark_mica_chrome();
            snap_ = engine_.query_snapshot();
            load_history_.push_back(snap_.memory_load_percent);
            tray_.create(
                hwnd_,
                d2d_factory_.Get(),
                dwrite_factory_.Get(),
                snap_.memory_load_percent,
                config_.auto_ram_percent_threshold,
                make_tray_tooltip()
            );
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
            } else if (wparam == kTimerAnimId) {
                step_animations();
            }
            return 0;

        case WM_HOTKEY:
            if (wparam == kHotkeyId) {
                execute_clean(make_safe_options(), L"Shortcut Safe Clean");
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
            }
            break;

        case WM_DWMCOLORIZATIONCOLORCHANGED:
        case WM_SETTINGCHANGE:
            if (config_.sync_windows_accent) {
                refresh_accent_color();
                if (IsWindowVisible(hwnd_)) {
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            break;

        case WM_SETCURSOR:
            if (LOWORD(lparam) == HTCLIENT) {
                POINT pt{};
                if (GetCursorPos(&pt) && ScreenToClient(hwnd_, &pt) && hit_test(pt) != ControlId::None) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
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
            const ControlId hit = hit_test(pt);
            if (hit != hovered_id_) {
                hovered_id_ = hit;
                ensure_anim_timer();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            mouse_tracked_ = false;
            if (hovered_id_ != ControlId::None) {
                hovered_id_ = ControlId::None;
                ensure_anim_timer();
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
                SetCapture(hwnd_);
                ensure_anim_timer();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            const POINT pt{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            const ControlId hit = hit_test(pt);
            const ControlId pressed = pressed_id_;
            pressed_id_ = ControlId::None;
            hovered_id_ = hit;
            if (GetCapture() == hwnd_) {
                ReleaseCapture();
            }
            ensure_anim_timer();
            if (hit != ControlId::None && hit == pressed) {
                handle_click(hit);
            } else {
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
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

        case WM_SIZE:
            if (wparam != SIZE_MINIMIZED) {
                rebuild_layout();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;

        case WM_ACTIVATE:
            if (LOWORD(wparam) == WA_INACTIVE) {
                const bool had_state =
                    (hovered_id_ != ControlId::None || pressed_id_ != ControlId::None || capturing_hotkey_);
                hovered_id_ = ControlId::None;
                pressed_id_ = ControlId::None;
                mouse_tracked_ = false;
                if (capturing_hotkey_) {
                    capturing_hotkey_ = false;
                    rebuild_layout();
                }
                if (had_state) {
                    ensure_anim_timer();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            break;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wparam);
            const auto* suggested = reinterpret_cast<const RECT*>(lparam);
            const int new_w = suggested->right - suggested->left;
            const int new_h = suggested->bottom - suggested->top;
            SetWindowPos(
                hwnd_,
                nullptr,
                suggested->left,
                suggested->top,
                new_w,
                new_h,
                SWP_NOZORDER | SWP_NOACTIVATE
            );
            text_formats_.clear();
            update_window_region(new_w, new_h);
            tray_.refresh_icon();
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
            update_installing_ = false;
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
            if (lparam == WM_MBUTTONUP) {
                execute_clean(make_safe_options(), L"System Tray Quick Clean");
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
                    IsWindowVisible(hwnd_) != FALSE,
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
                    execute_clean(make_safe_options(), L"System Tray Safe Clean");
                    break;
                case kCmdDeepClean:
                    execute_clean(config_.deep_clean, L"System Tray Deep Clean");
                    break;
                case kCmdToggleAuto:
                    handle_click(ControlId::ChkAutoClean);
                    break;
                case kCmdToggleLowPrioStandby:
                    handle_click(ControlId::ChkLowPrioStandby);
                    break;
                case kCmdOpenSettings:
                    ShowWindow(hwnd_, SW_SHOW);
                    SetForegroundWindow(hwnd_);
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
            KillTimer(hwnd_, kTimerRefreshId);
            stop_anim_timer();
            UnregisterHotKey(hwnd_, kHotkeyId);
            tray_.destroy();
            text_formats_.clear();
            solid_brush_.Reset();
            dc_rt_.Reset();
            release_backbuffer();
            PostQuitMessage(0);
            return 0;
        }
    }

    return DefWindowProcW(hwnd_, msg, wparam, lparam);
}

}  // namespace rambai
