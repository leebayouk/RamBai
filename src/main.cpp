#include "config.hpp"
#include "main_window.hpp"
#include "memory_engine.hpp"
#include "updater.hpp"
#include "version.hpp"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cwchar>
#include <string_view>

namespace {

class ScopedHandle {
public:
    explicit ScopedHandle(HANDLE h = nullptr) noexcept : handle_(h) {}
    ~ScopedHandle() noexcept { reset(); }
    ScopedHandle(const ScopedHandle&) = delete;
    ScopedHandle& operator=(const ScopedHandle&) = delete;

    void reset(HANDLE h = nullptr) noexcept {
        if (handle_ && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = h;
    }

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE handle_ = nullptr;
};

class ComSession {
public:
    ComSession() noexcept {
        initialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE));
    }
    ~ComSession() noexcept {
        if (initialized_) {
            CoUninitialize();
        }
    }
    ComSession(const ComSession&) = delete;
    ComSession& operator=(const ComSession&) = delete;

private:
    bool initialized_ = false;
};

int run_cli_mode(rambai::MemoryEngine& engine, const rambai::AppConfig& cfg, std::wstring_view arg) {
    rambai::CleanOptions opts{};
    if (arg == L"--clean-standby") {
        opts = rambai::MemoryEngine::standby_only_preset(cfg.deep_clean.low_priority_standby_only);
    } else if (arg == L"--clean-safe") {
        opts = rambai::MemoryEngine::safe_preset(cfg.deep_clean.low_priority_standby_only);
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
    HeapSetInformation(nullptr, HeapEnableTerminationOnCorruption, nullptr, 0);
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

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
        MessageBoxW(nullptr, L"Failed to resolve Windows kernel memory functions.", rambai::kAppName, MB_ICONERROR);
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

    ScopedHandle single_instance(CreateMutexW(nullptr, TRUE, L"Local\\RamBai_SingleInstance_Mutex"));
    DWORD mutex_err = GetLastError();
    auto is_duplicate_instance = [&]() noexcept {
        return (single_instance && mutex_err == ERROR_ALREADY_EXISTS) ||
               (!single_instance && mutex_err == ERROR_ACCESS_DENIED);
    };
    if (is_duplicate_instance() && cleanup_pid != 0) {
        for (int attempt = 0; attempt < 25; ++attempt) {
            single_instance.reset();
            Sleep(100);
            single_instance.reset(CreateMutexW(nullptr, TRUE, L"Local\\RamBai_SingleInstance_Mutex"));
            mutex_err = GetLastError();
            if (!is_duplicate_instance()) {
                break;
            }
        }
    }
    if (is_duplicate_instance()) {
        if (HWND existing = FindWindowW(L"RamBaiMainWindowClass", nullptr)) {
            DWORD existing_pid = 0;
            GetWindowThreadProcessId(existing, &existing_pid);
            if (existing_pid != 0) {
                AllowSetForegroundWindow(existing_pid);
            }
            const UINT msg_show = RegisterWindowMessageW(rambai::kShowWindowMsgName);
            if (msg_show == 0 || !PostMessageW(existing, msg_show, 0, 0)) {
                ShowWindow(existing, IsIconic(existing) ? SW_RESTORE : SW_SHOW);
                SetForegroundWindow(existing);
            }
        }
        return 0;
    }

    ComSession com_session;

    rambai::MainWindow window(engine, cfg, ini_path);
    if (!window.create(instance, force_minimized)) {
        return 1;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}
