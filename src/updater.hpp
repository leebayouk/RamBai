#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace rambai {

struct UpdateInfo {
    bool success = false;
    bool update_available = false;
    std::wstring latest_tag;
    std::wstring exe_url;
    std::wstring sha256_url;
    std::wstring error;
};

struct UpdateInstallResult {
    bool success = false;
    std::wstring message;
};

UpdateInfo check_for_update(const std::wstring& github_repo);
UpdateInstallResult download_and_install_update(const UpdateInfo& info);
void cleanup_stale_update_files(DWORD previous_pid) noexcept;

}  // namespace rambai
