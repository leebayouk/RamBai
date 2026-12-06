#pragma once

#include "memory_engine.hpp"

#include <cstdint>
#include <string>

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
    uint32_t hotkey_modifiers = MOD_CONTROL | MOD_ALT;
    uint32_t hotkey_vk = 'R';
    bool auto_check_updates = true;
    std::wstring update_repo = L"leebayouk/RamBai";
};

std::wstring get_ini_path();
AppConfig load_config(const std::wstring& path);
void save_config(const std::wstring& path, const AppConfig& cfg);

}  // namespace rambai
