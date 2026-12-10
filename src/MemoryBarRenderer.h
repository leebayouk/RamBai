// RamBai UI - leebayouk
#pragma once

#include "MemoryQuery.h"

#include <d2d1_1.h>
#include <dwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>

struct MemoryBarResources {
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    ComPtr<ID2D1SolidColorBrush> trackBrush;
    ComPtr<ID2D1SolidColorBrush> activeBrush;
    ComPtr<ID2D1SolidColorBrush> standbyBrush;
    ComPtr<ID2D1SolidColorBrush> freeDotBrush;
    ComPtr<ID2D1SolidColorBrush> labelBrush;
    ComPtr<ID2D1SolidColorBrush> valueBrush;

    ComPtr<IDWriteTextFormat> labelFormat;
    ComPtr<IDWriteTextFormat> valueFormat;
    ComPtr<IDWriteTypography> tabularNums;

    HRESULT Init(ID2D1DeviceContext* dc, IDWriteFactory* dwrite) {
        if (!dc || !dwrite) return E_INVALIDARG;

        auto makeBrush = [&](uint32_t rgb, float alpha, ComPtr<ID2D1SolidColorBrush>& out) {
            return dc->CreateSolidColorBrush(D2D1::ColorF(rgb, alpha), out.ReleaseAndGetAddressOf());
        };

        HRESULT hr = S_OK;
        if (FAILED(hr = makeBrush(0xFFFFFF, 0.09f, trackBrush))) return hr;
        if (FAILED(hr = makeBrush(0x38BDF8, 1.00f, activeBrush))) return hr;
        if (FAILED(hr = makeBrush(0xF59E0B, 0.78f, standbyBrush))) return hr;
        if (FAILED(hr = makeBrush(0x94A3B8, 0.75f, freeDotBrush))) return hr;
        if (FAILED(hr = makeBrush(0xCBD5E1, 0.72f, labelBrush))) return hr;
        if (FAILED(hr = makeBrush(0xF8FAFC, 0.96f, valueBrush))) return hr;

        hr = dwrite->CreateTextFormat(
            L"Segoe UI Variable Text", nullptr,
            DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            12.0f, L"", labelFormat.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        hr = dwrite->CreateTextFormat(
            L"Segoe UI Variable Text", nullptr,
            DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
            13.5f, L"", valueFormat.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        hr = dwrite->CreateTypography(tabularNums.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        DWRITE_FONT_FEATURE tnum{ DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, 1 };
        return tabularNums->AddFontFeature(tnum);
    }
};

inline void DrawTabularText(
    ID2D1DeviceContext* dc,
    IDWriteFactory* dwrite,
    IDWriteTextFormat* format,
    IDWriteTypography* tabularNums,
    ID2D1Brush* brush,
    const wchar_t* text,
    const D2D1_RECT_F& rect)
{
    const UINT32 len = static_cast<UINT32>(wcslen(text));
    Microsoft::WRL::ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite->CreateTextLayout(
            text, len, format,
            rect.right - rect.left, rect.bottom - rect.top,
            &layout))) {
        return;
    }

    if (tabularNums) {
        layout->SetTypography(tabularNums, DWRITE_TEXT_RANGE{ 0, len });
    }
    dc->DrawTextLayout(D2D1::Point2F(rect.left, rect.top), layout.Get(), brush);
}

inline void DrawMemoryBreakdown(
    ID2D1DeviceContext* dc,
    ID2D1Factory1* d2dFactory,
    IDWriteFactory* dwrite,
    const MemoryBarResources& res,
    const MemorySnapshot& snap,
    const D2D1_RECT_F& bounds)
{
    if (!dc || !d2dFactory || !dwrite || snap.totalBytes == 0) return;

    const float total = static_cast<float>(snap.totalBytes);
    const float activeRatio = std::clamp(static_cast<float>(snap.activeBytes) / total, 0.0f, 1.0f);
    const float standbyRatio = snap.hasDetailedBreakdown
        ? std::clamp(static_cast<float>(snap.standbyBytes) / total, 0.0f, 1.0f - activeRatio)
        : 0.0f;

    constexpr float kBarHeight = 10.0f;
    constexpr float kBarRadius = 5.0f;
    constexpr float kLegendTopGap = 12.0f;

    const D2D1_RECT_F barRect = D2D1::RectF(
        bounds.left, bounds.top, bounds.right, bounds.top + kBarHeight);
    const D2D1_ROUNDED_RECT roundedBar = D2D1::RoundedRect(barRect, kBarRadius, kBarRadius);

    dc->FillRoundedRectangle(roundedBar, res.trackBrush.Get());

    Microsoft::WRL::ComPtr<ID2D1RoundedRectangleGeometry> clipGeom;
    if (SUCCEEDED(d2dFactory->CreateRoundedRectangleGeometry(roundedBar, &clipGeom))) {
        const float barWidth = barRect.right - barRect.left;
        const float activeW = barWidth * activeRatio;
        const float standbyW = barWidth * standbyRatio;

        dc->PushLayer(D2D1::LayerParameters1(barRect, clipGeom.Get()), nullptr);

        if (activeW > 0.5f) {
            dc->FillRectangle(
                D2D1::RectF(barRect.left, barRect.top, barRect.left + activeW, barRect.bottom),
                res.activeBrush.Get());
        }

        if (snap.hasDetailedBreakdown && standbyW > 0.5f) {
            dc->FillRectangle(
                D2D1::RectF(barRect.left + activeW, barRect.top,
                            barRect.left + activeW + standbyW, barRect.bottom),
                res.standbyBrush.Get());
        }

        dc->PopLayer();
    }

    struct LegendItem {
        const wchar_t* label;
        uint64_t bytes;
        ID2D1SolidColorBrush* dotBrush;
    };

    const uint64_t availBytes = (snap.totalBytes > snap.activeBytes)
        ? (snap.totalBytes - snap.activeBytes)
        : 0;

    LegendItem items[3]{};
    int count = 0;

    if (snap.hasDetailedBreakdown) {
        items[0] = { L"Active",  snap.activeBytes,  res.activeBrush.Get() };
        items[1] = { L"Standby", snap.standbyBytes, res.standbyBrush.Get() };
        items[2] = { L"Free",    snap.freeBytes,    res.freeDotBrush.Get() };
        count = 3;
    } else {
        items[0] = { L"Active",    snap.activeBytes, res.activeBrush.Get() };
        items[1] = { L"Available", availBytes,       res.freeDotBrush.Get() };
        count = 2;
    }

    const float legendTop = barRect.bottom + kLegendTopGap;
    const float colWidth = (bounds.right - bounds.left) / static_cast<float>(count);
    constexpr float kDotRadius = 3.5f;
    constexpr double kBytesPerGiB = 1024.0 * 1024.0 * 1024.0;

    for (int i = 0; i < count; ++i) {
        const float colLeft = bounds.left + colWidth * static_cast<float>(i);
        const float colRight = colLeft + colWidth - 6.0f;

        dc->FillEllipse(
            D2D1::Ellipse(D2D1::Point2F(colLeft + kDotRadius, legendTop + 7.5f), kDotRadius, kDotRadius),
            items[i].dotBrush);

        const D2D1_RECT_F labelRect = D2D1::RectF(colLeft + 12.0f, legendTop, colRight, legendTop + 16.0f);
        dc->DrawText(
            items[i].label,
            static_cast<UINT32>(wcslen(items[i].label)),
            res.labelFormat.Get(),
            labelRect,
            res.labelBrush.Get());

        const double gb = static_cast<double>(items[i].bytes) / kBytesPerGiB;
        const double pct = (static_cast<double>(items[i].bytes) / static_cast<double>(snap.totalBytes)) * 100.0;

        wchar_t valueBuf[48];
        swprintf_s(valueBuf, L"%.1f GB  %.0f%%", gb, pct);

        const D2D1_RECT_F valueRect = D2D1::RectF(colLeft, legendTop + 17.0f, colRight, legendTop + 36.0f);
        DrawTabularText(
            dc, dwrite, res.valueFormat.Get(), res.tabularNums.Get(),
            res.valueBrush.Get(), valueBuf, valueRect);
    }
}
