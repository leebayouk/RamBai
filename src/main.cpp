#include "config.hpp"
#include "main_window.hpp"
#include "memory_engine.hpp"
#include "updater.hpp"
#include "version.hpp"

#include <windows.h>
#include <objidl.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdlib>
#include <cwchar>
#include <string_view>

namespace Gdiplus {
using std::max;
using std::min;
}  // namespace Gdiplus

#include <gdiplus.h>

namespace {

class GdiplusSession {
public:
    GdiplusSession() noexcept {
        Gdiplus::GdiplusStartupInput input{};
        ok_ = (Gdiplus::GdiplusStartup(&token_, &input, nullptr) == Gdiplus::Ok);
    }

    ~GdiplusSession() noexcept {
        if (ok_) {
            Gdiplus::GdiplusShutdown(token_);
        }
    }

    GdiplusSession(const GdiplusSession&) = delete;
    GdiplusSession& operator=(const GdiplusSession&) = delete;

    [[nodiscard]] bool ok() const noexcept { return ok_; }

private:
    ULONG_PTR token_ = 0;
    bool ok_ = false;
};

int run_cli_mode(rambai::MemoryEngine& engine, const rambai::AppConfig& cfg, std::wstring_view arg) {
    rambai::CleanOptions opts{};
    if (arg == L"--clean-standby") {
        opts = rambai::MemoryEngine::standby_only_preset();
    } else if (arg == L"--clean-safe") {
        opts = rambai::MemoryEngine::safe_preset();
    } else if (arg == L"--clean-deep") {
        opts = cfg.deep_clean;
    } else {
        return -1;
    }

    const auto report = engine.run_clean(opts);
    return (report.steps_failed == 0) ? 0 : 2;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    DWORD cleanup_pid = 0;
    bool force_minimized = false;
    std::wstring cli_cmd;

    int argc = 0;
    if (LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring_view arg(argv[i]);
            if (arg == L"--minimized") {
                force_minimized = true;
            } else if (arg == L"--cleanup-old" && (i + 1) < argc) {
                cleanup_pid = static_cast<DWORD>(std::wcstoul(argv[++i], nullptr, 10));
            } else if (arg == L"--clean-standby" || arg == L"--clean-safe" || arg == L"--clean-deep") {
                cli_cmd = std::wstring(arg);
            }
        }
        LocalFree(argv);
    }

    rambai::cleanup_stale_update_files(cleanup_pid);

    rambai::MemoryEngine engine;
    if (!engine.init()) {
        MessageBoxW(nullptr, L"Failed to resolve ntdll memory APIs.", rambai::kAppName, MB_ICONERROR);
        return 1;
    }

    const std::wstring ini_path = rambai::get_ini_path();
    rambai::AppConfig cfg = rambai::load_config(ini_path);

    if (!cli_cmd.empty()) {
        return run_cli_mode(engine, cfg, cli_cmd);
    }

    if (cfg.start_minimized) {
        force_minimized = true;
    }

    HANDLE single_instance = CreateMutexW(nullptr, TRUE, L"Local\\RamBai_SingleInstance_Mutex");
    if (single_instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(L"RamBaiMainWindowClass", nullptr)) {
            ShowWindow(existing, SW_SHOW);
            SetForegroundWindow(existing);
        }
        CloseHandle(single_instance);
        return 0;
    }

    GdiplusSession gdiplus;
    if (!gdiplus.ok()) {
        if (single_instance) {
            CloseHandle(single_instance);
        }
        MessageBoxW(nullptr, L"Failed to initialize GDI+.", rambai::kAppName, MB_ICONERROR);
        return 1;
    }

    int exit_code = 0;
    {
        rambai::MainWindow window(engine, cfg, ini_path);
        if (!window.create(instance, force_minimized)) {
            if (single_instance) {
                CloseHandle(single_instance);
            }
            return 1;
        }

        MSG msg{};
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        exit_code = static_cast<int>(msg.wParam);
    }

    if (single_instance) {
        CloseHandle(single_instance);
    }
    return exit_code;
}
