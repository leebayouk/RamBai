#include "config.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <unordered_set>

namespace rambai {

namespace {

std::wstring get_executable_path() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size()) {
            buf.resize(len);
            return buf;
        }
        if (buf.size() >= 32768) {
            return {};
        }
        buf.resize(buf.size() * 2);
    }
}

bool read_bool(const std::wstring& path, const wchar_t* sec, const wchar_t* key, bool def) {
    return GetPrivateProfileIntW(sec, key, def ? 1 : 0, path.c_str()) != 0;
}

std::wstring read_str(
    const std::wstring& path,
    const wchar_t* sec,
    const wchar_t* key,
    const wchar_t* def,
    DWORD max_chars = 256
) {
    std::wstring buf(max_chars, L'\0');
    const DWORD len = GetPrivateProfileStringW(sec, key, def, buf.data(), max_chars, path.c_str());
    buf.resize(len);
    return buf;
}

std::wstring trim_ws(std::wstring_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::iswspace(static_cast<wint_t>(sv[start]))) {
        ++start;
    }
    size_t end = sv.size();
    while (end > start && std::iswspace(static_cast<wint_t>(sv[end - 1]))) {
        --end;
    }
    return std::wstring(sv.substr(start, end - start));
}

uint32_t read_u32(
    const std::wstring& path,
    const wchar_t* sec,
    const wchar_t* key,
    uint32_t def,
    uint32_t min_v,
    uint32_t max_v
) {
    const std::wstring raw = trim_ws(read_str(path, sec, key, L"", 64));
    if (raw.empty()) {
        return std::clamp<uint32_t>(def, min_v, max_v);
    }
    errno = 0;
    wchar_t* end = nullptr;
    const long long val = std::wcstoll(raw.c_str(), &end, 10);
    if (end == raw.c_str() || *end != L'\0') {
        return std::clamp<uint32_t>(def, min_v, max_v);
    }
    if (errno == ERANGE) {
        return (val < 0) ? min_v : max_v;
    }
    return static_cast<uint32_t>(std::clamp<long long>(val, min_v, max_v));
}

uint64_t read_u64(const std::wstring& path, const wchar_t* sec, const wchar_t* key, uint64_t def) {
    const std::wstring raw = trim_ws(read_str(path, sec, key, L"", 64));
    if (raw.empty() || raw.front() == L'-') {
        return def;
    }
    errno = 0;
    wchar_t* end = nullptr;
    const unsigned long long val = std::wcstoull(raw.c_str(), &end, 10);
    if (errno == ERANGE || end == raw.c_str() || *end != L'\0') {
        return def;
    }
    return static_cast<uint64_t>(val);
}

bool is_valid_github_repo(std::wstring_view repo) noexcept {
    const size_t slash = repo.find(L'/');
    if (slash == std::wstring_view::npos || slash == 0 || slash + 1 >= repo.size()) {
        return false;
    }
    if (repo.find(L'/', slash + 1) != std::wstring_view::npos) {
        return false;
    }
    for (wchar_t ch : repo) {
        if (ch == L'/') {
            continue;
        }
        const bool ok =
            (ch >= L'a' && ch <= L'z') ||
            (ch >= L'A' && ch <= L'Z') ||
            (ch >= L'0' && ch <= L'9') ||
            ch == L'-' || ch == L'_' || ch == L'.';
        if (!ok) {
            return false;
        }
    }
    return true;
}

std::vector<std::wstring> parse_csv_list(const std::wstring& raw) {
    std::vector<std::wstring> out;
    std::unordered_set<std::wstring> seen;
    size_t pos = 0;
    while (pos <= raw.size()) {
        const size_t comma = raw.find(L',', pos);
        const std::wstring_view token = (comma == std::wstring::npos)
            ? std::wstring_view(raw).substr(pos)
            : std::wstring_view(raw).substr(pos, comma - pos);
        std::wstring cleaned = trim_ws(token);
        if (!cleaned.empty()) {
            if (seen.insert(MemoryEngine::to_lower_copy(cleaned)).second) {
                out.push_back(std::move(cleaned));
            }
        }
        if (comma == std::wstring::npos) {
            break;
        }
        pos = comma + 1;
    }
    return out;
}

std::wstring join_csv_list(const std::vector<std::wstring>& items) {
    std::wstring out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i > 0) {
            out += L",";
        }
        for (wchar_t ch : items[i]) {
            if (ch != L'\r' && ch != L'\n') {
                out.push_back(ch);
            }
        }
    }
    return out;
}

}  // namespace

std::wstring get_ini_path() {
    const std::wstring exe_path = get_executable_path();
    if (exe_path.empty()) {
        return L"RamBai.ini";
    }
    std::filesystem::path p(exe_path);
    p.replace_filename(L"RamBai.ini");
    return p.wstring();
}

AppConfig load_config(const std::wstring& path) {
    AppConfig cfg{};
    cfg.deep_clean.working_sets = read_bool(path, L"Clean", L"WorkingSets", true);
    cfg.deep_clean.system_file_cache = read_bool(path, L"Clean", L"SystemFileCache", true);
    cfg.deep_clean.modified_list = read_bool(path, L"Clean", L"ModifiedList", true);
    cfg.deep_clean.standby_list = read_bool(path, L"Clean", L"StandbyList", true);
    cfg.deep_clean.low_priority_standby_only =
        read_bool(path, L"Clean", L"LowPriorityStandbyOnly", false);
    cfg.deep_clean.combine_pages = read_bool(path, L"Clean", L"CombinePages", true);
    cfg.deep_clean.registry_cache = read_bool(path, L"Clean", L"RegistryCache", true);
    cfg.deep_clean.auto_protect_foreground =
        read_bool(path, L"Clean", L"AutoProtectForeground", true);
    cfg.deep_clean.excluded_processes =
        parse_csv_list(read_str(path, L"Clean", L"ExcludedProcesses", L"", 4096));

    cfg.auto_clean_enabled = read_bool(path, L"Auto", L"Enabled", false);
    cfg.auto_clean_safe_only = read_bool(path, L"Auto", L"SafeCleanOnly", true);
    cfg.pause_in_fullscreen = read_bool(path, L"Auto", L"PauseInFullscreen", true);
    cfg.auto_ram_percent_threshold = read_u32(path, L"Auto", L"RamPercentThreshold", 85, 50, 99);
    cfg.auto_standby_mb_threshold =
        read_u32(path, L"Auto", L"StandbyMbThreshold", 2048, 256, 65536);
    cfg.auto_free_mb_floor = read_u32(path, L"Auto", L"FreeMbFloor", 1024, 128, 32768);
    cfg.auto_cooldown_seconds = read_u32(path, L"Auto", L"CooldownSeconds", 120, 15, 3600);

    cfg.start_minimized = read_bool(path, L"General", L"StartMinimized", false);
    cfg.minimize_on_close = read_bool(path, L"General", L"MinimizeOnClose", true);
    cfg.sync_windows_accent = read_bool(path, L"General", L"SyncWindowsAccent", false);
    cfg.snow_theme = read_bool(path, L"UI", L"SnowTheme", true);
    cfg.hotkey_modifiers =
        read_u32(path, L"General", L"HotkeyModifiers", MOD_CONTROL | MOD_ALT, 0, 15);
    cfg.hotkey_vk = read_u32(path, L"General", L"HotkeyVK", 'R', 0x08, 0xFE);

    cfg.auto_check_updates = read_bool(path, L"Updates", L"AutoCheck", true);
    cfg.update_repo = trim_ws(read_str(path, L"Updates", L"Repo", L"leebayouk/RamBai"));
    if (!is_valid_github_repo(cfg.update_repo)) {
        cfg.update_repo = L"leebayouk/RamBai";
    }

    cfg.lifetime_reclaimed_bytes = read_u64(path, L"Stats", L"LifetimeReclaimedBytes", 0);
    cfg.lifetime_clean_count = read_u32(path, L"Stats", L"LifetimeCleanCount", 0, 0, 100000000);
    return cfg;
}

void save_config(const std::wstring& path, const AppConfig& cfg) {
    const std::wstring excluded_csv = join_csv_list(cfg.deep_clean.excluded_processes);
    const std::wstring repo = is_valid_github_repo(cfg.update_repo)
        ? cfg.update_repo
        : std::wstring(L"leebayouk/RamBai");

    const std::wstring content = std::format(
        L"[Clean]\r\n"
        L"WorkingSets={}\r\n"
        L"SystemFileCache={}\r\n"
        L"ModifiedList={}\r\n"
        L"StandbyList={}\r\n"
        L"LowPriorityStandbyOnly={}\r\n"
        L"CombinePages={}\r\n"
        L"RegistryCache={}\r\n"
        L"AutoProtectForeground={}\r\n"
        L"ExcludedProcesses={}\r\n"
        L"\r\n"
        L"[Auto]\r\n"
        L"Enabled={}\r\n"
        L"SafeCleanOnly={}\r\n"
        L"PauseInFullscreen={}\r\n"
        L"RamPercentThreshold={}\r\n"
        L"StandbyMbThreshold={}\r\n"
        L"FreeMbFloor={}\r\n"
        L"CooldownSeconds={}\r\n"
        L"\r\n"
        L"[General]\r\n"
        L"StartMinimized={}\r\n"
        L"MinimizeOnClose={}\r\n"
        L"SyncWindowsAccent={}\r\n"
        L"HotkeyModifiers={}\r\n"
        L"HotkeyVK={}\r\n"
        L"\r\n"
        L"[UI]\r\n"
        L"SnowTheme={}\r\n"
        L"\r\n"
        L"[Updates]\r\n"
        L"AutoCheck={}\r\n"
        L"Repo={}\r\n"
        L"\r\n"
        L"[Stats]\r\n"
        L"LifetimeReclaimedBytes={}\r\n"
        L"LifetimeCleanCount={}\r\n",
        cfg.deep_clean.working_sets ? 1 : 0,
        cfg.deep_clean.system_file_cache ? 1 : 0,
        cfg.deep_clean.modified_list ? 1 : 0,
        cfg.deep_clean.standby_list ? 1 : 0,
        cfg.deep_clean.low_priority_standby_only ? 1 : 0,
        cfg.deep_clean.combine_pages ? 1 : 0,
        cfg.deep_clean.registry_cache ? 1 : 0,
        cfg.deep_clean.auto_protect_foreground ? 1 : 0,
        excluded_csv,
        cfg.auto_clean_enabled ? 1 : 0,
        cfg.auto_clean_safe_only ? 1 : 0,
        cfg.pause_in_fullscreen ? 1 : 0,
        cfg.auto_ram_percent_threshold,
        cfg.auto_standby_mb_threshold,
        cfg.auto_free_mb_floor,
        cfg.auto_cooldown_seconds,
        cfg.start_minimized ? 1 : 0,
        cfg.minimize_on_close ? 1 : 0,
        cfg.sync_windows_accent ? 1 : 0,
        cfg.hotkey_modifiers,
        cfg.hotkey_vk,
        cfg.snow_theme ? 1 : 0,
        cfg.auto_check_updates ? 1 : 0,
        repo,
        cfg.lifetime_reclaimed_bytes,
        cfg.lifetime_clean_count
    );

    auto write_utf16le = [&](const std::filesystem::path& target) -> bool {
        std::ofstream out(target, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        static constexpr unsigned char kBom[2] = {0xFF, 0xFE};
        out.write(reinterpret_cast<const char*>(kBom), sizeof(kBom));
        out.write(
            reinterpret_cast<const char*>(content.data()),
            static_cast<std::streamsize>(content.size() * sizeof(wchar_t))
        );
        out.flush();
        return out.good();
    };

    const std::wstring tmp_path = path + L".tmp";
    bool saved = false;
    if (write_utf16le(std::filesystem::path(tmp_path))) {
        if (MoveFileExW(tmp_path.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            saved = true;
        } else {
            DeleteFileW(tmp_path.c_str());
        }
    }
    if (!saved) {
        write_utf16le(std::filesystem::path(path));
    }
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
}

bool is_process_excluded(const AppConfig& cfg, std::wstring_view process_name) {
    const std::wstring needle = MemoryEngine::to_lower_copy(process_name);
    return std::any_of(
        cfg.deep_clean.excluded_processes.begin(),
        cfg.deep_clean.excluded_processes.end(),
        [&](const std::wstring& item) { return MemoryEngine::to_lower_copy(item) == needle; }
    );
}

bool add_excluded_process(AppConfig& cfg, std::wstring_view process_name) {
    const std::wstring cleaned = trim_ws(process_name);
    if (cleaned.empty() || is_process_excluded(cfg, cleaned)) {
        return false;
    }
    cfg.deep_clean.excluded_processes.push_back(cleaned);
    return true;
}

bool remove_excluded_process(AppConfig& cfg, std::wstring_view process_name) {
    const std::wstring needle = MemoryEngine::to_lower_copy(process_name);
    const auto old_size = cfg.deep_clean.excluded_processes.size();
    cfg.deep_clean.excluded_processes.erase(
        std::remove_if(
            cfg.deep_clean.excluded_processes.begin(),
            cfg.deep_clean.excluded_processes.end(),
            [&](const std::wstring& item) { return MemoryEngine::to_lower_copy(item) == needle; }
        ),
        cfg.deep_clean.excluded_processes.end()
    );
    return cfg.deep_clean.excluded_processes.size() != old_size;
}

std::wstring format_hotkey(uint32_t modifiers, uint32_t vk) {
    std::wstring out;
    auto append_part = [&](const wchar_t* part) {
        if (!out.empty()) {
            out += L" + ";
        }
        out += part;
    };

    if ((modifiers & MOD_CONTROL) != 0) {
        append_part(L"Control");
    }
    if ((modifiers & MOD_ALT) != 0) {
        append_part(L"Alt");
    }
    if ((modifiers & MOD_SHIFT) != 0) {
        append_part(L"Shift");
    }
    if ((modifiers & MOD_WIN) != 0) {
        append_part(L"Windows");
    }

    if ((vk >= '0' && vk <= '9') || (vk >= 'A' && vk <= 'Z')) {
        wchar_t key_str[2]{static_cast<wchar_t>(vk), L'\0'};
        append_part(key_str);
    } else if (vk >= VK_F1 && vk <= VK_F24) {
        const std::wstring fkey = std::format(L"F{}", (vk - VK_F1) + 1);
        append_part(fkey.c_str());
    } else {
        switch (vk) {
            case VK_BACK: append_part(L"Backspace"); break;
            case VK_SPACE: append_part(L"Space"); break;
            case VK_RETURN: append_part(L"Enter"); break;
            case VK_TAB: append_part(L"Tab"); break;
            case VK_HOME: append_part(L"Home"); break;
            case VK_END: append_part(L"End"); break;
            case VK_INSERT: append_part(L"Insert"); break;
            case VK_DELETE: append_part(L"Delete"); break;
            case VK_PRIOR: append_part(L"Page Up"); break;
            case VK_NEXT: append_part(L"Page Down"); break;
            case VK_UP: append_part(L"Up"); break;
            case VK_DOWN: append_part(L"Down"); break;
            case VK_LEFT: append_part(L"Left"); break;
            case VK_RIGHT: append_part(L"Right"); break;
            default: {
                const UINT ch = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0xFFFFu;
                if (ch >= 0x21 && ch <= 0x7E) {
                    wchar_t key_str[2]{static_cast<wchar_t>(ch), L'\0'};
                    append_part(key_str);
                } else {
                    const std::wstring hex = std::format(L"Key 0x{:02X}", vk);
                    append_part(hex.c_str());
                }
                break;
            }
        }
    }
    return out;
}

}  // namespace rambai
