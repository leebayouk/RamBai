#include "config.hpp"
#include "main_window.hpp"
#include "memory_engine.hpp"
#include "updater.hpp"
#include "version.hpp"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cstdlib>
#include <cwchar>
#include <string_view>

namespace {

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

    if (cleanup_pid != 0) {
        if (HANDLE old_proc = OpenProcess(SYNCHRONIZE, FALSE, cleanup_pid)) {
            WaitForSingleObject(old_proc, 5000);
            CloseHandle(old_proc);
        }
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

    HANDLE single_instance = CreateMutexW(nullptr, TRUE, L"Local\\RamBai_SingleInstance_Mutex");
    if (single_instance && GetLastError() == ERROR_ALREADY_EXISTS && cleanup_pid != 0) {
        for (int attempt = 0; attempt < 25; ++attempt) {
            CloseHandle(single_instance);
            Sleep(100);
            single_instance = CreateMutexW(nullptr, TRUE, L"Local\\RamBai_SingleInstance_Mutex");
            if (single_instance && GetLastError() != ERROR_ALREADY_EXISTS) {
                break;
            }
        }
    }
    if (single_instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(L"RamBaiMainWindowClass", nullptr)) {
            ShowWindow(existing, SW_SHOW);
            SetForegroundWindow(existing);
        }
        CloseHandle(single_instance);
        return 0;
    }

    ComSession com_session;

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
