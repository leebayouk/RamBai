#include "GamingSafetyDetector.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <algorithm>
#include <cwctype>
#include <iterator>

namespace {

std::wstring ToLower(std::wstring text) {
    std::transform(text.begin(), text.end(), text.begin(),
        [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return text;
}

std::wstring ExtractFileNameLower(const wchar_t* path) {
    if (!path || !path[0]) return {};
    std::wstring name(path);
    const size_t slash = name.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        name.erase(0, slash + 1);
    }
    return ToLower(std::move(name));
}

std::wstring GetProcessNameByPid(DWORD pid) {
    if (pid == 0) return {};

    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc) return {};

    wchar_t pathBuf[MAX_PATH * 2]{};
    DWORD size = static_cast<DWORD>(std::size(pathBuf));
    std::wstring result;
    if (QueryFullProcessImageNameW(proc, 0, pathBuf, &size)) {
        result = ExtractFileNameLower(pathBuf);
    }

    CloseHandle(proc);
    return result;
}

bool IsShellOrDesktopWindow(HWND hwnd) {
    if (!hwnd || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return true;
    }
    if (hwnd == GetDesktopWindow() || hwnd == GetShellWindow()) {
        return true;
    }

    wchar_t className[64]{};
    if (GetClassNameW(hwnd, className, static_cast<int>(std::size(className))) > 0) {
        if (wcscmp(className, L"Progman") == 0 ||
            wcscmp(className, L"WorkerW") == 0 ||
            wcscmp(className, L"Shell_TrayWnd") == 0 ||
            wcscmp(className, L"Shell_SecondaryTrayWnd") == 0) {
            return true;
        }
    }
    return false;
}

bool IsIgnoredShellProcess(const std::wstring& lowerExe) {
    return lowerExe == L"explorer.exe" ||
           lowerExe == L"shellexperiencehost.exe" ||
           lowerExe == L"startmenuexperiencehost.exe" ||
           lowerExe == L"searchhost.exe" ||
           lowerExe == L"lockapp.exe";
}

bool CheckFullscreenApi() {
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    if (FAILED(SHQueryUserNotificationState(&state))) {
        return false;
    }
    return state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_BUSY;
}

bool CheckBorderlessFullscreen(HWND fg, const std::wstring& fgProcName) {
    if (IsShellOrDesktopWindow(fg) || IsIgnoredShellProcess(fgProcName)) {
        return false;
    }

    const LONG_PTR style = GetWindowLongPtrW(fg, GWL_STYLE);
    if ((style & WS_CAPTION) == WS_CAPTION) {
        return false;
    }

    RECT winRect{};
    if (!GetWindowRect(fg, &winRect)) {
        return false;
    }

    HMONITOR monitor = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    if (!monitor) {
        return false;
    }

    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(monitor, &mi)) {
        return false;
    }

    const RECT& mon = mi.rcMonitor;
    return winRect.left <= mon.left &&
           winRect.top <= mon.top &&
           winRect.right >= mon.right &&
           winRect.bottom >= mon.bottom;
}

std::wstring FindExcludedRunningProcess(const std::unordered_set<std::wstring>& excludedSet) {
    if (excludedSet.empty()) return {};

    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return {};
    }

    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);

    std::wstring matched;
    if (Process32FirstW(snap, &pe)) {
        do {
            std::wstring lowerName = ToLower(pe.szExeFile);
            if (excludedSet.find(lowerName) != excludedSet.end()) {
                matched = std::move(lowerName);
                break;
            }
        } while (Process32NextW(snap, &pe));
    }

    CloseHandle(snap);
    return matched;
}

} // namespace

void GamingSafetyDetector::SetManualPause(bool paused) {
    manualPaused_ = paused;
}

bool GamingSafetyDetector::IsManualPaused() const {
    return manualPaused_;
}

void GamingSafetyDetector::ResetCooldown() {
    lastActiveTickMs_ = 0;
    lastMatchedDetail_.clear();
}

GamingSafetyStatus GamingSafetyDetector::Evaluate(
    const GamingSafetyConfig& config,
    bool scanBackgroundProcesses)
{
    if (manualPaused_) {
        return { true, PauseReason::ManualPause, {}, 0 };
    }

    if (!config.enabled) {
        ResetCooldown();
        return { false, PauseReason::None, {}, 0 };
    }

    HWND fg = GetForegroundWindow();
    DWORD fgPid = 0;
    if (fg) {
        GetWindowThreadProcessId(fg, &fgPid);
    }
    const std::wstring fgProcName = GetProcessNameByPid(fgPid);

    auto recordAndReturn = [&](PauseReason reason, std::wstring detail) -> GamingSafetyStatus {
        lastActiveTickMs_ = GetTickCount64();
        lastMatchedDetail_ = detail;
        return { true, reason, std::move(detail), 0 };
    };

    if (config.pauseOnFullscreen && CheckFullscreenApi()) {
        return recordAndReturn(PauseReason::FullscreenApi, fgProcName);
    }

    if (config.pauseOnFullscreen && CheckBorderlessFullscreen(fg, fgProcName)) {
        return recordAndReturn(PauseReason::BorderlessFullscreen, fgProcName);
    }

    if (!fgProcName.empty() && config.excludedSet.find(fgProcName) != config.excludedSet.end()) {
        return recordAndReturn(PauseReason::ExcludedProcess, fgProcName);
    }

    if (scanBackgroundProcesses && !config.excludedSet.empty()) {
        std::wstring matched = FindExcludedRunningProcess(config.excludedSet);
        if (!matched.empty()) {
            return recordAndReturn(PauseReason::ExcludedProcess, std::move(matched));
        }
    }

    if (lastActiveTickMs_ != 0 && config.cooldownSeconds > 0) {
        const uint64_t now = GetTickCount64();
        const uint64_t elapsedMs = (now >= lastActiveTickMs_) ? (now - lastActiveTickMs_) : 0;
        const uint64_t cooldownMs = static_cast<uint64_t>(config.cooldownSeconds) * 1000ULL;

        if (elapsedMs < cooldownMs) {
            const uint32_t remainingSec = static_cast<uint32_t>((cooldownMs - elapsedMs + 999ULL) / 1000ULL);
            return { true, PauseReason::PostGameCooldown, lastMatchedDetail_, remainingSec };
        }
        ResetCooldown();
    }

    return { false, PauseReason::None, {}, 0 };
}
