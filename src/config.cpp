#include "config.hpp"

#include <algorithm>
#include <filesystem>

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
    const wchar_t* def
) {
    wchar_t buf[256]{};
    const DWORD len = GetPrivateProfileStringW(sec, key, def, buf, 256, path.c_str());
    return std::wstring(buf, len);
}

void write_u32(const std::wstring& path, const wchar_t* sec, const wchar_t* key, uint32_t val) {
    const std::wstring s = std::to_wstring(val);
    WritePrivateProfileStringW(sec, key, s.c_str(), path.c_str());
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

    cfg.auto_clean_enabled = read_bool(path, L"Auto", L"Enabled", false);
    cfg.auto_clean_safe_only = read_bool(path, L"Auto", L"SafeCleanOnly", true);
    cfg.pause_in_fullscreen = read_bool(path, L"Auto", L"PauseInFullscreen", true);
    cfg.auto_ram_percent_threshold = read_u32(path, L"Auto", L"RamPercentThreshold", 85, 50, 99);
    cfg.auto_standby_mb_threshold =
        read_u32(path, L"Auto", L"StandbyMbThreshold", 2048, 256, 65536);
    cfg.auto_free_mb_floor = read_u32(path, L"Auto", L"FreeMbFloor", 1024, 128, 32768);
    cfg.auto_cooldown_seconds = read_u32(path, L"Auto", L"CooldownSeconds", 120, 15, 3600);

    cfg.start_minimized = read_bool(path, L"General", L"StartMinimized", false);
    cfg.hotkey_modifiers =
        read_u32(path, L"General", L"HotkeyModifiers", MOD_CONTROL | MOD_ALT, 0, 15);
    cfg.hotkey_vk = read_u32(path, L"General", L"HotkeyVK", 'R', 0x08, 0xFE);

    cfg.auto_check_updates = read_bool(path, L"Updates", L"AutoCheck", true);
    cfg.update_repo = read_str(path, L"Updates", L"Repo", L"leebayouk/RamBai");
    if (cfg.update_repo.find(L'/') == std::wstring::npos) {
        cfg.update_repo = L"leebayouk/RamBai";
    }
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

    write_u32(path, L"Auto", L"Enabled", cfg.auto_clean_enabled ? 1 : 0);
    write_u32(path, L"Auto", L"SafeCleanOnly", cfg.auto_clean_safe_only ? 1 : 0);
    write_u32(path, L"Auto", L"PauseInFullscreen", cfg.pause_in_fullscreen ? 1 : 0);
    write_u32(path, L"Auto", L"RamPercentThreshold", cfg.auto_ram_percent_threshold);
    write_u32(path, L"Auto", L"StandbyMbThreshold", cfg.auto_standby_mb_threshold);
    write_u32(path, L"Auto", L"FreeMbFloor", cfg.auto_free_mb_floor);
    write_u32(path, L"Auto", L"CooldownSeconds", cfg.auto_cooldown_seconds);

    write_u32(path, L"General", L"StartMinimized", cfg.start_minimized ? 1 : 0);
    write_u32(path, L"General", L"HotkeyModifiers", cfg.hotkey_modifiers);
    write_u32(path, L"General", L"HotkeyVK", cfg.hotkey_vk);

    write_u32(path, L"Updates", L"AutoCheck", cfg.auto_check_updates ? 1 : 0);
    WritePrivateProfileStringW(L"Updates", L"Repo", cfg.update_repo.c_str(), path.c_str());
}

}  // namespace rambai
