#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>

struct GamingSafetyConfig {
    bool enabled = true;
    bool pauseOnFullscreen = true;
    uint32_t cooldownSeconds = 20;
    std::vector<std::wstring> excludedProcesses;
    std::unordered_set<std::wstring> excludedSet;

    void RebuildSet() {
        excludedSet.clear();
        std::vector<std::wstring> unique;
        unique.reserve(excludedProcesses.size());

        for (const auto& raw : excludedProcesses) {
            std::wstring clean = NormalizeProcessName(raw);
            if (!clean.empty() && excludedSet.insert(clean).second) {
                unique.push_back(std::move(clean));
            }
        }
        excludedProcesses = std::move(unique);
    }

    static std::wstring NormalizeProcessName(std::wstring name) {
        auto isSpace = [](wchar_t ch) { return std::iswspace(ch) != 0; };
        while (!name.empty() && isSpace(name.front())) name.erase(name.begin());
        while (!name.empty() && isSpace(name.back())) name.pop_back();

        const size_t slash = name.find_last_of(L"\\/");
        if (slash != std::wstring::npos) {
            name.erase(0, slash + 1);
        }

        std::transform(name.begin(), name.end(), name.begin(),
            [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
        return name;
    }

    static GamingSafetyConfig Default() {
        GamingSafetyConfig cfg;
        cfg.excludedProcesses = {
            L"valorant.exe",
            L"valorant-win64-shipping.exe",
            L"cs2.exe",
            L"dota2.exe",
            L"league of legends.exe",
            L"fortniteclient-win64-shipping.exe",
            L"r5apex.exe",
            L"overwatch.exe",
            L"genshinimpact.exe",
            L"geometrydash.exe",
            L"javaw.exe"
        };
        cfg.RebuildSet();
        return cfg;
    }
};

namespace ConfigCodec {

inline std::wstring Utf8ToWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring wide(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), len);
    return wide;
}

inline std::string WideToUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string utf8(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), utf8.data(), len, nullptr, nullptr);
    return utf8;
}

inline std::string Trim(std::string s) {
    auto isSpace = [](unsigned char ch) { return std::isspace(ch) != 0; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

inline bool ParseBool(const std::string& v, bool fallback) {
    if (v == "1" || v == "true" || v == "TRUE") return true;
    if (v == "0" || v == "false" || v == "FALSE") return false;
    return fallback;
}

inline std::vector<std::wstring> SplitProcessList(const std::string& csv) {
    std::vector<std::wstring> items;
    size_t start = 0;
    while (start <= csv.size()) {
        const size_t comma = csv.find(',', start);
        const std::string token = (comma == std::string::npos)
            ? csv.substr(start)
            : csv.substr(start, comma - start);

        std::wstring wide = GamingSafetyConfig::NormalizeProcessName(Utf8ToWide(token));
        if (!wide.empty()) {
            items.push_back(std::move(wide));
        }

        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return items;
}

inline std::string JoinProcessList(const std::vector<std::wstring>& list) {
    std::string out;
    for (size_t i = 0; i < list.size(); ++i) {
        if (i > 0) out += ',';
        out += WideToUtf8(list[i]);
    }
    return out;
}

inline GamingSafetyConfig LoadGamingSafetyConfig(const std::filesystem::path& path) {
    GamingSafetyConfig cfg = GamingSafetyConfig::Default();

    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return cfg;
    }

    bool hasExplicitExclusionKey = false;
    std::string line;
    while (std::getline(in, line)) {
        line = Trim(line);
        if (line.empty() || line[0] == ';' || line[0] == '#' || line[0] == '[') {
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        const std::string key = Trim(line.substr(0, eq));
        const std::string val = Trim(line.substr(eq + 1));

        if (key == "gaming_safety_enabled") {
            cfg.enabled = ParseBool(val, cfg.enabled);
        } else if (key == "pause_on_fullscreen") {
            cfg.pauseOnFullscreen = ParseBool(val, cfg.pauseOnFullscreen);
        } else if (key == "gaming_cooldown_sec") {
            try {
                const long parsed = std::stol(val);
                cfg.cooldownSeconds = static_cast<uint32_t>(std::clamp(parsed, 0L, 300L));
            } catch (...) {
            }
        } else if (key == "excluded_processes") {
            hasExplicitExclusionKey = true;
            cfg.excludedProcesses = SplitProcessList(val);
        }
    }

    if (hasExplicitExclusionKey) {
        cfg.RebuildSet();
    }
    return cfg;
}

inline bool SaveGamingSafetyConfig(const std::filesystem::path& path, const GamingSafetyConfig& rawCfg) {
    GamingSafetyConfig cfg = rawCfg;
    cfg.RebuildSet();
    cfg.cooldownSeconds = std::min(cfg.cooldownSeconds, 300u);

    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::vector<std::string> preservedLines;
    {
        std::ifstream in(path, std::ios::binary);
        std::string line;
        bool inGamingSection = false;
        while (std::getline(in, line)) {
            const std::string trimmed = Trim(line);
            if (!trimmed.empty() && trimmed.front() == '[' && trimmed.back() == ']') {
                inGamingSection = (trimmed == "[GamingSafety]");
                if (inGamingSection) continue;
            }
            if (inGamingSection) continue;

            const size_t eq = trimmed.find('=');
            if (eq != std::string::npos) {
                const std::string key = Trim(trimmed.substr(0, eq));
                if (key == "gaming_safety_enabled" ||
                    key == "pause_on_fullscreen" ||
                    key == "gaming_cooldown_sec" ||
                    key == "excluded_processes") {
                    continue;
                }
            }
            preservedLines.push_back(line);
        }
    }

    std::filesystem::path tmpPath = path;
    tmpPath += L".tmp";

    {
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) return false;

        for (const auto& existing : preservedLines) {
            out << existing << "\r\n";
        }
        if (!preservedLines.empty() && !preservedLines.back().empty()) {
            out << "\r\n";
        }

        out << "[GamingSafety]\r\n";
        out << "gaming_safety_enabled=" << (cfg.enabled ? "1" : "0") << "\r\n";
        out << "pause_on_fullscreen=" << (cfg.pauseOnFullscreen ? "1" : "0") << "\r\n";
        out << "gaming_cooldown_sec=" << cfg.cooldownSeconds << "\r\n";
        out << "excluded_processes=" << JoinProcessList(cfg.excludedProcesses) << "\r\n";

        out.flush();
        if (!out.good()) return false;
    }

    return MoveFileExW(
        tmpPath.c_str(),
        path.c_str(),
        MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
}

} // namespace ConfigCodec
