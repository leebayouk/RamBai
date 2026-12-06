#pragma once

#include "nt_memory_api.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rambai {

struct MemorySnapshot {
    uint64_t total_phys_bytes = 0;
    uint64_t avail_phys_bytes = 0;
    uint64_t total_commit_bytes = 0;
    uint64_t avail_commit_bytes = 0;
    uint32_t memory_load_percent = 0;

    bool has_kernel_lists = false;
    uint64_t active_bytes = 0;
    uint64_t modified_bytes = 0;
    uint64_t standby_bytes = 0;
    uint64_t standby_low_prio_bytes = 0;
    uint64_t free_zero_bytes = 0;

    bool has_file_cache = false;
    uint64_t file_cache_bytes = 0;
};

struct ProcessMemoryEntry {
    DWORD pid = 0;
    std::wstring name;
    uint64_t working_set_bytes = 0;
};

struct CleanOptions {
    bool working_sets = true;
    bool system_file_cache = true;
    bool modified_list = true;
    bool standby_list = true;
    bool low_priority_standby_only = false;
    bool combine_pages = true;
    bool registry_cache = true;
    bool auto_protect_foreground = true;
    std::vector<std::wstring> excluded_processes;
};

struct StepOutcome {
    const wchar_t* name = L"";
    nt::NtStatus status = 0;
    bool attempted = false;
    uint64_t pages_combined = 0;
};

struct CleanReport {
    int64_t avail_delta_bytes = 0;
    int64_t standby_delta_bytes = 0;
    int64_t free_delta_bytes = 0;
    uint64_t combined_bytes = 0;
    uint32_t elapsed_ms = 0;
    uint32_t steps_succeeded = 0;
    uint32_t steps_failed = 0;
    uint32_t processes_trimmed = 0;
    uint32_t processes_skipped = 0;
    std::vector<StepOutcome> steps;
};

class MemoryEngine {
public:
    bool init() noexcept;

    [[nodiscard]] bool is_elevated() const noexcept { return elevated_; }
    [[nodiscard]] bool has_profile_priv() const noexcept { return has_profile_priv_; }
    [[nodiscard]] bool has_quota_priv() const noexcept { return has_quota_priv_; }
    [[nodiscard]] bool has_debug_priv() const noexcept { return has_debug_priv_; }
    [[nodiscard]] uint64_t page_size() const noexcept { return page_size_; }

    [[nodiscard]] MemorySnapshot query_snapshot() const noexcept;
    [[nodiscard]] CleanReport run_clean(const CleanOptions& options) const;
    [[nodiscard]] std::vector<ProcessMemoryEntry> query_top_processes(size_t max_count) const;
    [[nodiscard]] bool trim_process(DWORD pid, int64_t* reclaimed_bytes_out = nullptr) const noexcept;

    static CleanOptions safe_preset(bool low_priority_standby_only = false) noexcept;
    static CleanOptions standby_only_preset(bool low_priority_standby_only = false) noexcept;
    static bool is_fullscreen_app_active() noexcept;
    static std::wstring query_foreground_process_name();
    static std::wstring to_lower_copy(std::wstring_view text);
    static std::wstring format_bytes(uint64_t bytes);
    static std::wstring format_signed_mb(int64_t delta_bytes);

private:
    nt::NtApiTable api_{};
    uint64_t page_size_ = 4096;
    bool elevated_ = false;
    bool has_profile_priv_ = false;
    bool has_quota_priv_ = false;
    bool has_debug_priv_ = false;
};

}  // namespace rambai
