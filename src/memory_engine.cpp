#include "memory_engine.hpp"

#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <format>

namespace rambai {

bool MemoryEngine::init() noexcept {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    if (si.dwPageSize != 0) {
        page_size_ = si.dwPageSize;
    }

    if (!api_.init()) {
        return false;
    }

    elevated_ = nt::is_process_elevated();
    has_profile_priv_ = nt::enable_privilege(SE_PROF_SINGLE_PROCESS_NAME);
    has_quota_priv_ = nt::enable_privilege(SE_INCREASE_QUOTA_NAME);
    return true;
}

MemorySnapshot MemoryEngine::query_snapshot() const noexcept {
    MemorySnapshot snap{};

    MEMORYSTATUSEX ms{};
    ms.dwLength = sizeof(ms);
    if (GlobalMemoryStatusEx(&ms)) {
        snap.total_phys_bytes = ms.ullTotalPhys;
        snap.avail_phys_bytes = ms.ullAvailPhys;
        snap.total_commit_bytes = ms.ullTotalPageFile;
        snap.avail_commit_bytes = ms.ullAvailPageFile;
        snap.memory_load_percent = ms.dwMemoryLoad;
    }

    if (api_.query_sys_info) {
        nt::SystemMemoryListInformation list_info{};
        ULONG ret_len = 0;
        const auto st = api_.query_sys_info(
            nt::SystemInformationClass::SystemMemoryListInformation,
            &list_info,
            sizeof(list_info),
            &ret_len
        );
        if (nt::nt_success(st)) {
            snap.has_kernel_lists = true;
            snap.free_zero_bytes =
                (static_cast<uint64_t>(list_info.zero_page_count) +
                 static_cast<uint64_t>(list_info.free_page_count)) *
                page_size_;

            snap.modified_bytes =
                (static_cast<uint64_t>(list_info.modified_page_count) +
                 static_cast<uint64_t>(list_info.modified_no_write_page_count)) *
                page_size_;

            uint64_t standby_pages = 0;
            for (SIZE_T p : list_info.page_count_by_priority) {
                standby_pages += static_cast<uint64_t>(p);
            }
            snap.standby_bytes = standby_pages * page_size_;
            snap.standby_low_prio_bytes =
                static_cast<uint64_t>(list_info.page_count_by_priority[0]) * page_size_;

            const uint64_t non_active =
                snap.free_zero_bytes + snap.standby_bytes + snap.modified_bytes;
            snap.active_bytes =
                (snap.total_phys_bytes > non_active) ? (snap.total_phys_bytes - non_active) : 0;
        } else if (snap.total_phys_bytes >= snap.avail_phys_bytes) {
            snap.active_bytes = snap.total_phys_bytes - snap.avail_phys_bytes;
            snap.free_zero_bytes = snap.avail_phys_bytes;
        }

        nt::SystemFileCacheInformation fc{};
        ULONG fc_len = 0;
        const auto fc_st = api_.query_sys_info(
            nt::SystemInformationClass::SystemFileCacheInformationEx,
            &fc,
            sizeof(fc),
            &fc_len
        );
        if (nt::nt_success(fc_st)) {
            snap.has_file_cache = true;
            snap.file_cache_bytes = static_cast<uint64_t>(fc.current_size);
        }
    }

    return snap;
}

CleanReport MemoryEngine::run_clean(const CleanOptions& options) const {
    CleanReport report{};
    if (!api_.set_sys_info) {
        return report;
    }

    const auto before = query_snapshot();
    const auto t0 = std::chrono::steady_clock::now();

    auto record_step = [&](const wchar_t* name, nt::NtStatus st, uint64_t combined_pages = 0) {
        StepOutcome out{};
        out.name = name;
        out.status = st;
        out.attempted = true;
        out.pages_combined = combined_pages;
        report.steps.push_back(out);
        if (nt::nt_success(st)) {
            ++report.steps_succeeded;
        } else {
            ++report.steps_failed;
        }
    };

    auto exec_mem_list_cmd = [&](const wchar_t* name, nt::SystemMemoryListCommand cmd) {
        auto command = cmd;
        const auto st = api_.set_sys_info(
            nt::SystemInformationClass::SystemMemoryListInformation,
            &command,
            sizeof(command)
        );
        record_step(name, st);
    };

    if (options.registry_cache) {
        const auto st = api_.set_sys_info(
            nt::SystemInformationClass::SystemRegistryReconciliationInformation,
            nullptr,
            0
        );
        record_step(L"Registry Cache", st);
    }

    if (options.system_file_cache) {
        nt::SystemFileCacheInformation sfci{};
        sfci.minimum_working_set = MAXSIZE_T;
        sfci.maximum_working_set = MAXSIZE_T;
        const auto st = api_.set_sys_info(
            nt::SystemInformationClass::SystemFileCacheInformationEx,
            &sfci,
            sizeof(sfci)
        );
        record_step(L"System File Cache", st);
    }

    if (options.working_sets) {
        exec_mem_list_cmd(L"Working Sets", nt::SystemMemoryListCommand::MemoryEmptyWorkingSets);
    }

    if (options.modified_list) {
        exec_mem_list_cmd(L"Modified List", nt::SystemMemoryListCommand::MemoryFlushModifiedList);
    }

    if (options.standby_list) {
        if (options.low_priority_standby_only) {
            exec_mem_list_cmd(
                L"Low-Priority Standby",
                nt::SystemMemoryListCommand::MemoryPurgeLowPriorityStandbyList
            );
        } else {
            exec_mem_list_cmd(L"Standby List", nt::SystemMemoryListCommand::MemoryPurgeStandbyList);
        }
    }

    if (options.combine_pages) {
        nt::MemoryCombineInformationEx combine{};
        const auto st = api_.set_sys_info(
            nt::SystemInformationClass::SystemCombinePhysicalMemoryInformation,
            &combine,
            sizeof(combine)
        );
        const uint64_t pages = nt::nt_success(st) ? static_cast<uint64_t>(combine.pages_combined) : 0;
        report.combined_bytes = pages * page_size_;
        record_step(L"Combine Pages", st, pages);
    }

    const auto t1 = std::chrono::steady_clock::now();
    const auto after = query_snapshot();

    report.elapsed_ms = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(t1 - t0).count()
    );
    report.avail_delta_bytes =
        static_cast<int64_t>(after.avail_phys_bytes) - static_cast<int64_t>(before.avail_phys_bytes);
    report.standby_delta_bytes =
        static_cast<int64_t>(after.standby_bytes) - static_cast<int64_t>(before.standby_bytes);

    return report;
}

CleanOptions MemoryEngine::safe_preset() noexcept {
    CleanOptions opt{};
    opt.working_sets = false;
    opt.system_file_cache = false;
    opt.modified_list = false;
    opt.standby_list = true;
    opt.low_priority_standby_only = false;
    opt.combine_pages = true;
    opt.registry_cache = false;
    return opt;
}

CleanOptions MemoryEngine::standby_only_preset() noexcept {
    CleanOptions opt{};
    opt.working_sets = false;
    opt.system_file_cache = false;
    opt.modified_list = false;
    opt.standby_list = true;
    opt.low_priority_standby_only = false;
    opt.combine_pages = false;
    opt.registry_cache = false;
    return opt;
}

bool MemoryEngine::is_fullscreen_app_active() noexcept {
    QUERY_USER_NOTIFICATION_STATE state{};
    if (FAILED(SHQueryUserNotificationState(&state))) {
        return false;
    }
    return state == QUNS_BUSY ||
           state == QUNS_RUNNING_D3D_FULL_SCREEN ||
           state == QUNS_PRESENTATION_MODE;
}

std::wstring MemoryEngine::format_bytes(uint64_t bytes) {
    constexpr double kMiB = 1024.0 * 1024.0;
    constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
    if (bytes >= static_cast<uint64_t>(kGiB)) {
        return std::format(L"{:.2f} GB", static_cast<double>(bytes) / kGiB);
    }
    return std::format(L"{:.0f} MB", static_cast<double>(bytes) / kMiB);
}

std::wstring MemoryEngine::format_signed_mb(int64_t delta_bytes) {
    const double mb = static_cast<double>(delta_bytes) / (1024.0 * 1024.0);
    if (mb >= 0.0) {
        return std::format(L"+{:.0f} MB", mb);
    }
    return std::format(L"{:.0f} MB", mb);
}

}  // namespace rambai
