#include "config.hpp"

#include <algorithm>
#include <cstdlib>
#include <cwctype>
#include <filesystem>
#include <format>

namespace rambai {

namespace {

bool read_bool(const std::wstring& path, const wchar_t* sec, const wchar_t* key, bool def) {
    return GetPrivateProfileIntW(sec, key, def ? 1 : 0, path.c_str()) != 0;
}

uint32_t read_u32(
    const std::wstring& path,
    const wchar_t* sec,
    const wchar_t* key,
    uint32_t def,
    uint32_t min_v,
    uint32_t max_v
) {
    const UINT val = GetPrivateProfileIntW(sec, key, def, path.c_str());
    return std::clamp<uint32_t>(val, min_v, max_v);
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

uint64_t read_u64(const std::wstring& path, const wchar_t* sec, const wchar_t* key, uint64_t def) {
    const std::wstring raw = read_str(path, sec, key, L"", 64);
    if (raw.empty()) {
        return def;
    }
    wchar_t* end = nullptr;
    const unsigned long long val = std::wcstoull(raw.c_str(), &end, 10);
    if (end == raw.c_str()) {
        return def;
    }
    return static_cast<uint64_t>(val);
}

void write_u32(const std::wstring& path, const wchar_t* sec, const wchar_t* key, uint32_t val) {
    const std::wstring s = std::to_wstring(val);
    WritePrivateProfileStringW(sec, key, s.c_str(), path.c_str());
}

void write_u64(const std::wstring& path, const wchar_t* sec, const wchar_t* key, uint64_t val) {
    const std::wstring s = std::to_wstring(val);
    WritePrivateProfileStringW(sec, key, s.c_str(), path.c_str());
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

std::vector<std::wstring> parse_csv_list(const std::wstring& raw) {
    std::vector<std::wstring> out;
    size_t pos = 0;
    while (pos <= raw.size()) {
        const size_t comma = raw.find(L',', pos);
        const std::wstring_view token = (comma == std::wstring::npos)
            ? std::wstring_view(raw).substr(pos)
            : std::wstring_view(raw).substr(pos, comma - pos);
        std::wstring cleaned = trim_ws(token);
        if (!cleaned.empty()) {
            const std::wstring lower = MemoryEngine::to_lower_copy(cleaned);
            const bool dup = std::any_of(out.begin(), out.end(), [&](const std::wstring& existing) {
                return MemoryEngine::to_lower_copy(existing) == lower;
            });
            if (!dup) {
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
        out += items[i];
    }
    return out;
}

}  // namespace

std::wstring get_ini_path() {
    wchar_t exe_path[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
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
    cfg.hotkey_modifiers =
        read_u32(path, L"General", L"HotkeyModifiers", MOD_CONTROL | MOD_ALT, 0, 15);
    cfg.hotkey_vk = read_u32(path, L"General", L"HotkeyVK", 'R', 0x08, 0xFE);

    cfg.auto_check_updates = read_bool(path, L"Updates", L"AutoCheck", true);
    cfg.update_repo = read_str(path, L"Updates", L"Repo", L"leebayouk/RamBai");
    if (cfg.update_repo.find(L'/') == std::wstring::npos) {
        cfg.update_repo = L"leebayouk/RamBai";
    }

    cfg.lifetime_reclaimed_bytes = read_u64(path, L"Stats", L"LifetimeReclaimedBytes", 0);
    cfg.lifetime_clean_count = read_u32(path, L"Stats", L"LifetimeCleanCount", 0, 0, 100000000);
    return cfg;
}

void save_config(const std::wstring& path, const AppConfig& cfg) {
    write_u32(path, L"Clean", L"WorkingSets", cfg.deep_clean.working_sets ? 1 : 0);
    write_u32(path, L"Clean", L"SystemFileCache", cfg.deep_clean.system_file_cache ? 1 : 0);
    write_u32(path, L"Clean", L"ModifiedList", cfg.deep_clean.modified_list ? 1 : 0);
    write_u32(path, L"Clean", L"StandbyList", cfg.deep_clean.standby_list ? 1 : 0);
    write_u32(
        path,
        L"Clean",
        L"LowPriorityStandbyOnly",
        cfg.deep_clean.low_priority_standby_only ? 1 : 0
    );
    write_u32(path, L"Clean", L"CombinePages", cfg.deep_clean.combine_pages ? 1 : 0);
    write_u32(path, L"Clean", L"RegistryCache", cfg.deep_clean.registry_cache ? 1 : 0);
    write_u32(
        path,
        L"Clean",
        L"AutoProtectForeground",
        cfg.deep_clean.auto_protect_foreground ? 1 : 0
    );
    const std::wstring excluded_csv = join_csv_list(cfg.deep_clean.excluded_processes);
    WritePrivateProfileStringW(L"Clean", L"ExcludedProcesses", excluded_csv.c_str(), path.c_str());

    write_u32(path, L"Auto", L"Enabled", cfg.auto_clean_enabled ? 1 : 0);
    write_u32(path, L"Auto", L"SafeCleanOnly", cfg.auto_clean_safe_only ? 1 : 0);
    write_u32(path, L"Auto", L"PauseInFullscreen", cfg.pause_in_fullscreen ? 1 : 0);
    write_u32(path, L"Auto", L"RamPercentThreshold", cfg.auto_ram_percent_threshold);
    write_u32(path, L"Auto", L"StandbyMbThreshold", cfg.auto_standby_mb_threshold);
    write_u32(path, L"Auto", L"FreeMbFloor", cfg.auto_free_mb_floor);
    write_u32(path, L"Auto", L"CooldownSeconds", cfg.auto_cooldown_seconds);

    write_u32(path, L"General", L"StartMinimized", cfg.start_minimized ? 1 : 0);
    write_u32(path, L"General", L"MinimizeOnClose", cfg.minimize_on_close ? 1 : 0);
    write_u32(path, L"General", L"SyncWindowsAccent", cfg.sync_windows_accent ? 1 : 0);
    write_u32(path, L"General", L"HotkeyModifiers", cfg.hotkey_modifiers);
    write_u32(path, L"General", L"HotkeyVK", cfg.hotkey_vk);

    write_u32(path, L"Updates", L"AutoCheck", cfg.auto_check_updates ? 1 : 0);
    WritePrivateProfileStringW(L"Updates", L"Repo", cfg.update_repo.c_str(), path.c_str());

    write_u64(path, L"Stats", L"LifetimeReclaimedBytes", cfg.lifetime_reclaimed_bytes);
    write_u32(path, L"Stats", L"LifetimeCleanCount", cfg.lifetime_clean_count);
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
    } else if (vk >= VK_F1 && vk <= VK_F12) {
        const std::wstring fkey = std::format(L"F{}", (vk - VK_F1) + 1);
        append_part(fkey.c_str());
    } else {
        switch (vk) {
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
