#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <d2d1_1.h>
#include <d3d11.h>
#include <dcomp.h>
#include <dwrite.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <iterator>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dxgi.lib")

struct D2DCompositionContext {
    template <typename T>
    using ComPtr = Microsoft::WRL::ComPtr<T>;

    ComPtr<ID2D1Factory1> d2dFactory;
    ComPtr<IDWriteFactory> dwriteFactory;

    ComPtr<ID3D11Device> d3dDevice;
    ComPtr<ID2D1Device> d2dDevice;
    ComPtr<ID2D1DeviceContext> dc;
    ComPtr<IDXGISwapChain1> swapChain;
    ComPtr<ID2D1Bitmap1> targetBitmap;
    ComPtr<IDCompositionDevice> dcompDevice;
    ComPtr<IDCompositionTarget> dcompTarget;
    ComPtr<IDCompositionVisual> dcompVisual;

    HRESULT InitIndependent() {
        HRESULT hr = S_OK;
        if (!d2dFactory) {
            D2D1_FACTORY_OPTIONS opts{};
#ifdef _DEBUG
            opts.debugLevel = D2D1_DEBUG_LEVEL_INFORMATION;
#endif
            hr = D2D1CreateFactory(
                D2D1_FACTORY_TYPE_SINGLE_THREADED,
                __uuidof(ID2D1Factory1),
                &opts,
                reinterpret_cast<void**>(d2dFactory.ReleaseAndGetAddressOf()));
            if (FAILED(hr)) return hr;
        }

        if (!dwriteFactory) {
            hr = DWriteCreateFactory(
                DWRITE_FACTORY_TYPE_SHARED,
                __uuidof(IDWriteFactory),
                reinterpret_cast<IUnknown**>(dwriteFactory.ReleaseAndGetAddressOf()));
            if (FAILED(hr)) return hr;
        }

        return S_OK;
    }

    HRESULT InitDevice(HWND hwnd, UINT widthPx, UINT heightPx, float dpi) {
        if (!hwnd) return E_INVALIDARG;

        HRESULT hr = InitIndependent();
        if (FAILED(hr)) return hr;

        DiscardDevice();

        UINT d3dFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef _DEBUG
        d3dFlags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

        static constexpr D3D_FEATURE_LEVEL kLevels[] = {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };

        hr = D3D11CreateDevice(
            nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, d3dFlags,
            kLevels, static_cast<UINT>(std::size(kLevels)), D3D11_SDK_VERSION,
            d3dDevice.ReleaseAndGetAddressOf(), nullptr, nullptr);

        if (FAILED(hr)) {
            hr = D3D11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_WARP, nullptr, d3dFlags,
                kLevels, static_cast<UINT>(std::size(kLevels)), D3D11_SDK_VERSION,
                d3dDevice.ReleaseAndGetAddressOf(), nullptr, nullptr);
            if (FAILED(hr)) return hr;
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        hr = d3dDevice.As(&dxgiDevice);
        if (FAILED(hr)) return hr;

        ComPtr<IDXGIAdapter> adapter;
        hr = dxgiDevice->GetAdapter(&adapter);
        if (FAILED(hr)) return hr;

        ComPtr<IDXGIFactory2> dxgiFactory;
        hr = adapter->GetParent(IID_PPV_ARGS(&dxgiFactory));
        if (FAILED(hr)) return hr;

        hr = d2dFactory->CreateDevice(dxgiDevice.Get(), d2dDevice.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        hr = d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, dc.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        dc->SetDpi(dpi, dpi);

        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = (widthPx > 0) ? widthPx : 1;
        desc.Height = (heightPx > 0) ? heightPx : 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc = { 1, 0 };
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

        hr = dxgiFactory->CreateSwapChainForComposition(
            dxgiDevice.Get(), &desc, nullptr, swapChain.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        hr = DCompositionCreateDevice(
            dxgiDevice.Get(),
            IID_PPV_ARGS(dcompDevice.ReleaseAndGetAddressOf()));
        if (FAILED(hr)) return hr;

        hr = dcompDevice->CreateTargetForHwnd(hwnd, TRUE, dcompTarget.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        hr = dcompDevice->CreateVisual(dcompVisual.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        hr = dcompVisual->SetContent(swapChain.Get());
        if (FAILED(hr)) return hr;

        hr = dcompTarget->SetRoot(dcompVisual.Get());
        if (FAILED(hr)) return hr;

        hr = dcompDevice->Commit();
        if (FAILED(hr)) return hr;

        return BindBackBuffer(dpi);
    }

    HRESULT Resize(UINT widthPx, UINT heightPx, float dpi) {
        if (!dc || !swapChain) return E_UNEXPECTED;
        if (widthPx == 0 || heightPx == 0) return S_OK;

        dc->SetTarget(nullptr);
        targetBitmap.Reset();

        const HRESULT hr = swapChain->ResizeBuffers(0, widthPx, heightPx, DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) return hr;

        dc->SetDpi(dpi, dpi);
        return BindBackBuffer(dpi);
    }

    void DiscardDevice() {
        if (dc) dc->SetTarget(nullptr);
        targetBitmap.Reset();
        dcompVisual.Reset();
        dcompTarget.Reset();
        dcompDevice.Reset();
        swapChain.Reset();
        dc.Reset();
        d2dDevice.Reset();
        d3dDevice.Reset();
    }

private:
    HRESULT BindBackBuffer(float dpi) {
        ComPtr<IDXGISurface> surface;
        HRESULT hr = swapChain->GetBuffer(0, IID_PPV_ARGS(&surface));
        if (FAILED(hr)) return hr;

        const D2D1_BITMAP_PROPERTIES1 props = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            dpi,
            dpi);

        hr = dc->CreateBitmapFromDxgiSurface(surface.Get(), &props, targetBitmap.ReleaseAndGetAddressOf());
        if (FAILED(hr)) return hr;

        dc->SetTarget(targetBitmap.Get());
        return S_OK;
    }
};
