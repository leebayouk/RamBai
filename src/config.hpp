#pragma once

#include "memory_engine.hpp"

#include <cstdint>
#include <string>
#include <string_view>

namespace rambai {

struct AppConfig {
    CleanOptions deep_clean{};
    bool auto_clean_enabled = false;
    bool auto_clean_safe_only = true;
    bool pause_in_fullscreen = true;
    uint32_t auto_ram_percent_threshold = 85;
    uint32_t auto_standby_mb_threshold = 2048;
    uint32_t auto_free_mb_floor = 1024;
    uint32_t auto_cooldown_seconds = 120;
    bool start_minimized = false;
    bool minimize_on_close = true;
    bool sync_windows_accent = false;
    bool snow_theme = true;
    uint32_t hotkey_modifiers = MOD_CONTROL | MOD_ALT;
    uint32_t hotkey_vk = 'R';
    bool auto_check_updates = true;
    std::wstring update_repo = L"leebayouk/RamBai";
    uint64_t lifetime_reclaimed_bytes = 0;
    uint32_t lifetime_clean_count = 0;
};

std::wstring get_ini_path();
AppConfig load_config(const std::wstring& path);
void save_config(const std::wstring& path, const AppConfig& cfg);

[[nodiscard]] bool is_process_excluded(const AppConfig& cfg, std::wstring_view process_name);
bool add_excluded_process(AppConfig& cfg, std::wstring_view process_name);
bool remove_excluded_process(AppConfig& cfg, std::wstring_view process_name);
[[nodiscard]] std::wstring format_hotkey(uint32_t modifiers, uint32_t vk);

}  // namespace rambai
