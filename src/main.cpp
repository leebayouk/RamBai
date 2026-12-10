#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include "AutoUpdater.h"
#include "D2DCompositionContext.h"
#include "GamingSafetyConfig.h"
#include "GamingSafetyDetector.h"
#include "MemoryBarAnimator.h"
#include "MemoryBarRenderer.h"
#include "MemoryQuery.h"
#include "TrayController.h"
#include "WindowBackdrop.h"
#include "version.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <iterator>
#include <string>
#include <thread>

namespace {

constexpr wchar_t kWindowClassName[] = L"RamBaiMainWindow";
constexpr wchar_t kMutexName[]       = L"Local\\RamBai_SingleInstance";

// 0 falls back to IDI_APPLICATION until an icon resource is added to res/RamBai.rc
constexpr UINT kMainIconId = 0;

constexpr int kDefaultWidthDip  = 420;
constexpr int kDefaultHeightDip = 200;

constexpr UINT_PTR IDT_POLL         = 1;
constexpr UINT_PTR IDT_ANIM         = 2;
constexpr UINT_PTR IDT_UPDATE_DELAY = 3;

constexpr UINT WM_APP_TRAY            = WM_APP + 1;
constexpr UINT WM_APP_UPDATE_PROGRESS = WM_APP + 10;
constexpr UINT WM_APP_UPDATE_DONE     = WM_APP + 11;

constexpr UINT kPollVisibleMs  = 1000;
constexpr UINT kPollTrayMs     = 4000;
constexpr UINT kAnimFrameMs    = 16;
constexpr UINT kUpdateDelayMs  = 5000;

std::filesystem::path ResolveConfigPath() {
    wchar_t exeBuf[MAX_PATH * 2]{};
    const DWORD len = GetModuleFileNameW(nullptr, exeBuf, static_cast<DWORD>(std::size(exeBuf)));
    const std::filesystem::path portablePath =
        std::filesystem::path(std::wstring(exeBuf, len)).parent_path() / L"rambai.ini";

    if (std::filesystem::exists(portablePath)) {
        return portablePath;
    }

    wchar_t appData[MAX_PATH * 2]{};
    if (GetEnvironmentVariableW(L"APPDATA", appData, static_cast<DWORD>(std::size(appData))) > 0) {
        return std::filesystem::path(appData) / L"RamBai" / L"rambai.ini";
    }
    return portablePath;
}

bool PurgeStandbyList() {
    using NtSetSystemInformationFn = LONG(NTAPI*)(ULONG, PVOID, ULONG);
    static const auto ntSetSysInfo = []() -> NtSetSystemInformationFn {
        if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
            return reinterpret_cast<NtSetSystemInformationFn>(
                GetProcAddress(ntdll, "NtSetSystemInformation"));
        }
        return nullptr;
    }();

    if (!ntSetSysInfo) return false;

    constexpr ULONG kSystemMemoryListInformation = 80;
    ULONG command = 4; // MemoryPurgeStandbyList
    return ntSetSysInfo(kSystemMemoryListInformation, &command, sizeof(command)) >= 0;
}

class MainWindow {
public:
    explicit MainWindow(HINSTANCE hInst) : hInst_(hInst), configPath_(ResolveConfigPath()) {}

    bool Create(int nCmdShow) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = StaticWndProc;
        wc.hInstance = hInst_;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kWindowClassName;
        if (!RegisterClassExW(&wc)) return false;

        constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        constexpr DWORD exStyle = WS_EX_NOREDIRECTIONBITMAP;

        const UINT sysDpi = GetDpiForSystem();
        const RECT rc = WindowBackdrop::CalcInitialWindowRect(
            kDefaultWidthDip, kDefaultHeightDip, style, exStyle, sysDpi);

        const std::wstring title = std::wstring(L"RamBai v") + RAMBAI_VERSION_WSTR;
        hwnd_ = CreateWindowExW(
            exStyle,
            kWindowClassName,
            title.c_str(),
            style,
            CW_USEDEFAULT,
            CW_USEDEFAULT,
            rc.right - rc.left,
            rc.bottom - rc.top,
            nullptr,
            nullptr,
            hInst_,
            this);

        if (!hwnd_) return false;

        ShowWindow(hwnd_, nCmdShow);
        UpdateWindow(hwnd_);
        return true;
    }

private:
    static LRESULT CALLBACK StaticWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
        MainWindow* self = nullptr;
        if (msg == WM_NCCREATE) {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            self = static_cast<MainWindow*>(cs->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        } else {
            self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        }

        if (self) {
            return self->HandleMessage(msg, wParam, lParam);
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    LRESULT HandleMessage(UINT msg, WPARAM wParam, LPARAM lParam) {
        if (tray_.HandleWindowMessage(msg, wParam, lParam)) {
            return 0;
        }

        switch (msg) {
            case WM_CREATE:
                OnCreate();
                return 0;

            case WM_ERASEBKGND:
                return 1;

            case WM_DPICHANGED:
                OnDpiChanged(wParam, lParam);
                return 0;

            case WM_SIZE:
                OnSize(wParam, lParam);
                return 0;

            case WM_TIMER:
                if (wParam == IDT_POLL) {
                    OnPollTimer();
                } else if (wParam == IDT_ANIM) {
                    OnAnimTimer();
                } else if (wParam == IDT_UPDATE_DELAY) {
                    KillTimer(hwnd_, IDT_UPDATE_DELAY);
                    StartBackgroundUpdateCheck();
                }
                return 0;

            case WM_COMMAND:
                OnCommand(LOWORD(wParam));
                return 0;

            case WM_APP_UPDATE_PROGRESS:
                updateProgressPct_ = static_cast<int>(wParam);
                SyncTray();
                if (IsWindowActiveOnScreen()) InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;

            case WM_APP_UPDATE_DONE:
                updateProgressPct_ = -1;
                SyncTray();
                if (IsWindowActiveOnScreen()) InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;

            case WM_PAINT:
                OnPaint();
                return 0;

            case WM_CLOSE:
                SetWindowVisible(false);
                return 0;

            case WM_DESTROY:
                StopAnimTimer();
                KillTimer(hwnd_, IDT_POLL);
                KillTimer(hwnd_, IDT_UPDATE_DELAY);
                tray_.Shutdown();
                gfx_.DiscardDevice();
                PostQuitMessage(0);
                return 0;
        }

        return DefWindowProcW(hwnd_, msg, wParam, lParam);
    }

    void OnCreate() {
        EnableMemoryListPrivilege();

        if (!std::filesystem::exists(configPath_)) {
            ConfigCodec::SaveGamingSafetyConfig(configPath_, GamingSafetyConfig::Default());
        }
        safetyCfg_ = ConfigCodec::LoadGamingSafetyConfig(configPath_);

        dpi_ = static_cast<float>(GetDpiForWindow(hwnd_));
        micaEnabled_ = WindowBackdrop::EnableDarkMica(hwnd_);
        RecreateGraphics();

        tray_.Init(hwnd_, hInst_, WM_APP_TRAY, TrayIconIds{ kMainIconId, 0, 0, 0 });

        SetTimer(hwnd_, IDT_POLL, kPollVisibleMs, nullptr);
        SetTimer(hwnd_, IDT_UPDATE_DELAY, kUpdateDelayMs, nullptr);
        OnPollTimer();
    }

    void RecreateGraphics() {
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        const UINT w = static_cast<UINT>(rc.right - rc.left);
        const UINT h = static_cast<UINT>(rc.bottom - rc.top);

        if (SUCCEEDED(gfx_.InitDevice(hwnd_, w, h, dpi_))) {
            barRes_.Init(gfx_.dc.Get(), gfx_.dwriteFactory.Get());
        }
    }

    void OnDpiChanged(WPARAM wParam, LPARAM lParam) {
        dpi_ = static_cast<float>(HIWORD(wParam));
        if (gfx_.dc) {
            gfx_.dc->SetDpi(dpi_, dpi_);
        }

        const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
        if (suggested) {
            SetWindowPos(
                hwnd_, nullptr,
                suggested->left, suggested->top,
                suggested->right - suggested->left,
                suggested->bottom - suggested->top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void OnSize(WPARAM wParam, LPARAM lParam) {
        if (wParam == SIZE_MINIMIZED) {
            SetWindowVisible(false);
            return;
        }

        const UINT widthPx = LOWORD(lParam);
        const UINT heightPx = HIWORD(lParam);
        if (widthPx == 0 || heightPx == 0) return;

        const HRESULT hr = gfx_.Resize(widthPx, heightPx, dpi_);
        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
            RecreateGraphics();
        }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }

    void OnPaint() {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd_, &ps);

        if (!gfx_.dc || !gfx_.swapChain) {
            EndPaint(hwnd_, &ps);
            return;
        }

        gfx_.dc->BeginDraw();

        if (micaEnabled_) {
            gfx_.dc->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        } else {
            gfx_.dc->Clear(D2D1::ColorF(0x0F172A, 1.0f));
        }

        const D2D1_SIZE_F dipSize = gfx_.dc->GetSize();
        const D2D1_RECT_F barBounds = D2D1::RectF(20.0f, 72.0f, dipSize.width - 20.0f, 132.0f);
        DrawMemoryBreakdown(
            gfx_.dc.Get(),
            gfx_.d2dFactory.Get(),
            gfx_.dwriteFactory.Get(),
            barRes_,
            animator_.Current(),
            barBounds);

        if (updateProgressPct_ >= 0 && barRes_.activeBrush) {
            const float ratio = std::clamp(static_cast<float>(updateProgressPct_) / 100.0f, 0.0f, 1.0f);
            const D2D1_RECT_F progRect = D2D1::RectF(
                0.0f, dipSize.height - 3.0f, dipSize.width * ratio, dipSize.height);
            gfx_.dc->FillRectangle(progRect, barRes_.activeBrush.Get());
        }

        const HRESULT endHr = gfx_.dc->EndDraw();
        if (endHr == D2DERR_RECREATE_TARGET) {
            RecreateGraphics();
        } else {
            const HRESULT presentHr = gfx_.swapChain->Present(1, 0);
            if (presentHr == DXGI_ERROR_DEVICE_REMOVED || presentHr == DXGI_ERROR_DEVICE_RESET) {
                RecreateGraphics();
            }
        }

        EndPaint(hwnd_, &ps);
    }

    bool IsWindowActiveOnScreen() const {
        return hwnd_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_);
    }

    bool IsHighPressure(const MemorySnapshot& snap) const {
        if (snap.totalBytes == 0) return false;
        const double activePct = (static_cast<double>(snap.activeBytes) * 100.0) /
                                 static_cast<double>(snap.totalBytes);
        return activePct >= static_cast<double>(autoCleanThresholdPct_);
    }

    void OnPollTimer() {
        MemorySnapshot snap{};
        if (!QueryMemorySnapshot(snap)) return;

        const uint64_t now = GetTickCount64();
        const uint64_t minIntervalMs = static_cast<uint64_t>(autoCleanIntervalSec_) * 1000ULL;
        const bool intervalReady = (lastAutoCleanTickMs_ == 0) || ((now - lastAutoCleanTickMs_) >= minIntervalMs);
        const bool autoCleanDue = IsHighPressure(snap) && intervalReady;

        const bool scanBackground = autoCleanDue || !IsWindowActiveOnScreen();
        lastSafety_ = safetyDetector_.Evaluate(safetyCfg_, scanBackground);

        double animDuration = 0.20;
        if (autoCleanDue && !lastSafety_.isPaused) {
            PurgeStandbyList();
            lastAutoCleanTickMs_ = now;
            QueryMemorySnapshot(snap);
            animDuration = 0.35;
        }

        lastSnap_ = snap;
        animator_.SetTarget(lastSnap_, IsWindowActiveOnScreen() ? animDuration : 0.0);

        if (IsWindowActiveOnScreen()) {
            StartAnimTimerIfNeeded();
            InvalidateRect(hwnd_, nullptr, FALSE);
        }

        SyncTray();
    }

    void TriggerManualClean() {
        PurgeStandbyList();
        lastAutoCleanTickMs_ = GetTickCount64();

        MemorySnapshot snap{};
        if (QueryMemorySnapshot(snap)) {
            lastSnap_ = snap;
            animator_.SetTarget(lastSnap_, IsWindowActiveOnScreen() ? 0.35 : 0.0);
            if (IsWindowActiveOnScreen()) {
                StartAnimTimerIfNeeded();
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
        }
        SyncTray();
    }

    void StartAnimTimerIfNeeded() {
        if (!animTimerActive_ && animator_.IsAnimating()) {
            SetTimer(hwnd_, IDT_ANIM, kAnimFrameMs, nullptr);
            animTimerActive_ = true;
        }
    }

    void StopAnimTimer() {
        if (animTimerActive_) {
            KillTimer(hwnd_, IDT_ANIM);
            animTimerActive_ = false;
        }
    }

    void OnAnimTimer() {
        if (!IsWindowActiveOnScreen()) {
            StopAnimTimer();
            return;
        }

        const bool keepGoing = animator_.Update();
        InvalidateRect(hwnd_, nullptr, FALSE);
        if (!keepGoing) {
            StopAnimTimer();
        }
    }

    void SetWindowVisible(bool visible) {
        if (visible) {
            ShowWindow(hwnd_, SW_RESTORE);
            SetForegroundWindow(hwnd_);
            SetTimer(hwnd_, IDT_POLL, kPollVisibleMs, nullptr);
            OnPollTimer();
        } else {
            StopAnimTimer();
            ShowWindow(hwnd_, SW_HIDE);
            SetTimer(hwnd_, IDT_POLL, kPollTrayMs, nullptr);
        }
    }

    void SyncTray() {
        tray_.Update(
            lastSnap_,
            lastSafety_,
            safetyCfg_.enabled,
            IsHighPressure(lastSnap_),
            updateProgressPct_);
    }

    void StartBackgroundUpdateCheck() {
        bool expected = false;
        if (!updateInFlight_.compare_exchange_strong(expected, true)) {
            return;
        }

        HWND targetHwnd = hwnd_;
        std::thread([this, targetHwnd]() {
            UpdateReleaseInfo info;
            bool applied = false;

            if (CheckForReleaseUpdate(L"leebayouk", L"RamBai", RAMBAI_VERSION_STR, info) && info.hasUpdate) {
                int lastPct = -1;
                applied = DownloadVerifyAndApplyUpdate(info, [&](uint64_t done, uint64_t total) {
                    const int pct = (total > 0) ? static_cast<int>((done * 100ULL) / total) : 0;
                    if (pct != lastPct) {
                        lastPct = pct;
                        PostMessageW(targetHwnd, WM_APP_UPDATE_PROGRESS, static_cast<WPARAM>(pct), 0);
                    }
                });
            }

            updateInFlight_.store(false);
            if (applied) {
                PostMessageW(targetHwnd, WM_COMMAND, MAKEWPARAM(ID_TRAY_EXIT, 0), 0);
            } else {
                PostMessageW(targetHwnd, WM_APP_UPDATE_DONE, 0, 0);
            }
        }).detach();
    }

    void OnCommand(UINT cmdId) {
        switch (cmdId) {
            case ID_TRAY_OPEN:
                SetWindowVisible(true);
                break;

            case ID_TRAY_CLEAN_NOW:
                TriggerManualClean();
                break;

            case ID_TRAY_PAUSE_MANUAL:
                safetyDetector_.SetManualPause(!safetyDetector_.IsManualPaused());
                lastSafety_ = safetyDetector_.Evaluate(safetyCfg_, false);
                SyncTray();
                if (IsWindowActiveOnScreen()) InvalidateRect(hwnd_, nullptr, FALSE);
                break;

            case ID_TRAY_GAMING_SAFETY:
                safetyCfg_.enabled = !safetyCfg_.enabled;
                safetyDetector_.ResetCooldown();
                ConfigCodec::SaveGamingSafetyConfig(configPath_, safetyCfg_);
                lastSafety_ = safetyDetector_.Evaluate(safetyCfg_, false);
                SyncTray();
                if (IsWindowActiveOnScreen()) InvalidateRect(hwnd_, nullptr, FALSE);
                break;

            case ID_TRAY_CHECK_UPDATE:
                StartBackgroundUpdateCheck();
                break;

            case ID_TRAY_EXIT:
                DestroyWindow(hwnd_);
                break;
        }
    }

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    std::filesystem::path configPath_;

    float dpi_ = 96.0f;
    bool micaEnabled_ = false;

    D2DCompositionContext gfx_;
    MemoryBarResources barRes_;

    GamingSafetyConfig safetyCfg_;
    GamingSafetyDetector safetyDetector_;
    MemorySnapshot lastSnap_{};
    GamingSafetyStatus lastSafety_{};
    MemoryBarAnimator animator_;
    TrayController tray_;

    uint32_t autoCleanThresholdPct_ = 80;
    uint32_t autoCleanIntervalSec_ = 300;
    uint64_t lastAutoCleanTickMs_ = 0;

    std::atomic<bool> updateInFlight_{ false };
    int updateProgressPct_ = -1;
    bool animTimerActive_ = false;
};

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    HANDLE singleInstance = CreateMutexW(nullptr, TRUE, kMutexName);
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(kWindowClassName, nullptr)) {
            PostMessageW(existing, WM_COMMAND, MAKEWPARAM(ID_TRAY_OPEN, 0), 0);
        }
        if (singleInstance) CloseHandle(singleInstance);
        return 0;
    }

    CleanupPreviousBinary();
    TrayController::EnableDarkContextMenus();

    MainWindow app(hInst);
    if (!app.Create(nCmdShow)) {
        if (singleInstance) CloseHandle(singleInstance);
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (singleInstance) CloseHandle(singleInstance);
    return static_cast<int>(msg.wParam);
}
