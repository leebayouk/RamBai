#include "memory_engine.hpp"

#include <psapi.h>
#include <shellapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cwctype>
#include <format>
#include <thread>
#include <unordered_set>

namespace rambai {

namespace {

class UniqueHandle {
public:
    UniqueHandle() noexcept = default;
    explicit UniqueHandle(HANDLE h) noexcept : handle_(h) {}
    ~UniqueHandle() noexcept { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.handle_) {
        other.handle_ = nullptr;
    }
    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset(other.handle_);
            other.handle_ = nullptr;
        }
        return *this;
    }

    void reset(HANDLE h = nullptr) noexcept {
        if (handle_ && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = h;
    }

    [[nodiscard]] HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }

private:
    HANDLE handle_ = nullptr;
};

void enumerate_pids_into(std::vector<DWORD>& pids) {
    if (pids.size() < 1024) {
        pids.resize(1024);
    }
    size_t last_count = 0;
    for (int attempt = 0; attempt < 5; ++attempt) {
        DWORD needed = 0;
        if (!EnumProcesses(pids.data(), static_cast<DWORD>(pids.size() * sizeof(DWORD)), &needed)) {
            pids.clear();
            return;
        }
        const size_t count = static_cast<size_t>(needed) / sizeof(DWORD);
        last_count = count;
        if (count < pids.size()) {
            pids.resize(count);
            return;
        }
        if (attempt < 4) {
            pids.resize(pids.size() * 2);
        }
    }
    pids.resize(last_count);
}

std::wstring query_process_basename(HANDLE proc) {
    wchar_t path_buf[MAX_PATH * 2]{};
    DWORD len = static_cast<DWORD>(std::size(path_buf));
    if (!QueryFullProcessImageNameW(proc, 0, path_buf, &len) || len == 0) {
        return {};
    }
    const std::wstring_view full(path_buf, len);
    const size_t sep = full.find_last_of(L"\\/");
    if (sep != std::wstring_view::npos && sep + 1 < full.size()) {
        return std::wstring(full.substr(sep + 1));
    }
    return std::wstring(full);
}

}  // namespace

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
    has_debug_priv_ = nt::enable_privilege(SE_DEBUG_NAME);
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
        snap.memory_load_percent = std::min<uint32_t>(ms.dwMemoryLoad, 100u);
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

    if (!snap.has_kernel_lists && snap.total_phys_bytes >= snap.avail_phys_bytes) {
        snap.active_bytes = snap.total_phys_bytes - snap.avail_phys_bytes;
        snap.free_zero_bytes = snap.avail_phys_bytes;
    }

    return snap;
}

CleanReport MemoryEngine::run_clean(const CleanOptions& options) const {
    CleanReport report{};
    if (!api_.set_sys_info) {
        return report;
    }
    const bool any_step =
        options.working_sets ||
        options.system_file_cache ||
        options.modified_list ||
        options.standby_list ||
        options.combine_pages ||
        options.registry_cache;
    if (!any_step) {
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

    // Overlap independent cache flushes only when multiple stages are active.
    const bool overlap_caches =
        options.working_sets || (options.registry_cache && options.system_file_cache);
    nt::NtStatus reg_status = 0;
    nt::NtStatus fc_status = 0;
    std::jthread reg_thread;
    std::jthread fc_thread;

    auto run_reg_cache = [&]() {
        reg_status = api_.set_sys_info(
            nt::SystemInformationClass::SystemRegistryReconciliationInformation,
            nullptr,
            0
        );
    };
    auto run_file_cache = [&]() {
        nt::SystemFileCacheInformation sfci{};
        sfci.minimum_working_set = MAXSIZE_T;
        sfci.maximum_working_set = MAXSIZE_T;
        fc_status = api_.set_sys_info(
            nt::SystemInformationClass::SystemFileCacheInformationEx,
            &sfci,
            sizeof(sfci)
        );
    };

    if (options.registry_cache) {
        if (overlap_caches) {
            reg_thread = std::jthread(run_reg_cache);
        } else {
            run_reg_cache();
        }
    }

    if (options.system_file_cache) {
        if (overlap_caches) {
            fc_thread = std::jthread(run_file_cache);
        } else {
            run_file_cache();
        }
    }

    bool ws_filtered = false;
    nt::NtStatus ws_status = 0;

    if (options.working_sets) {
        std::unordered_set<std::wstring> excluded;
        excluded.reserve(options.excluded_processes.size() + 1);
        for (const auto& name : options.excluded_processes) {
            if (!name.empty()) {
                excluded.insert(to_lower_copy(name));
            }
        }

        if (options.auto_protect_foreground) {
            const std::wstring fg_name = query_foreground_process_name();
            if (!fg_name.empty()) {
                excluded.insert(to_lower_copy(fg_name));
            }
        }

        if (excluded.empty()) {
            auto command = nt::SystemMemoryListCommand::MemoryEmptyWorkingSets;
            ws_status = api_.set_sys_info(
                nt::SystemInformationClass::SystemMemoryListInformation,
                &command,
                sizeof(command)
            );
        } else {
            ws_filtered = true;
            const DWORD self_pid = GetCurrentProcessId();
            thread_local std::vector<DWORD> pids;
            enumerate_pids_into(pids);
            const size_t total_pids = pids.size();

            constexpr size_t kChunkSize = 8;
            std::atomic<size_t> next_idx{0};
            std::atomic<size_t> trimmed{0};
            std::atomic<size_t> skipped{0};

            auto trim_worker = [&]() {
                wchar_t path_buf[MAX_PATH * 2]{};
                std::wstring lower_name;
                lower_name.reserve(64);
                size_t local_trimmed = 0;
                size_t local_skipped = 0;

                for (;;) {
                    const size_t start = next_idx.fetch_add(kChunkSize, std::memory_order_relaxed);
                    if (start >= total_pids) {
                        break;
                    }
                    const size_t end = std::min(start + kChunkSize, total_pids);
                    for (size_t idx = start; idx < end; ++idx) {
                        const DWORD pid = pids[idx];
                        if (pid == 0 || pid == 4 || pid == self_pid) {
                            continue;
                        }
                        UniqueHandle proc(
                            OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid)
                        );
                        if (!proc) {
                            continue;
                        }
                        DWORD len = static_cast<DWORD>(std::size(path_buf));
                        if (!QueryFullProcessImageNameW(proc.get(), 0, path_buf, &len) || len == 0) {
                            continue;
                        }
                        std::wstring_view name(path_buf, len);
                        const size_t sep = name.find_last_of(L"\\/");
                        if (sep != std::wstring_view::npos && sep + 1 < name.size()) {
                            name.remove_prefix(sep + 1);
                        }
                        lower_name.clear();
                        for (wchar_t ch : name) {
                            lower_name.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
                        }
                        if (excluded.contains(lower_name)) {
                            ++local_skipped;
                            continue;
                        }
                        if (EmptyWorkingSet(proc.get())) {
                            ++local_trimmed;
                        }
                    }
                }
                if (local_trimmed > 0) {
                    trimmed.fetch_add(local_trimmed, std::memory_order_relaxed);
                }
                if (local_skipped > 0) {
                    skipped.fetch_add(local_skipped, std::memory_order_relaxed);
                }
            };

            const unsigned int hw = std::thread::hardware_concurrency();
            const size_t worker_count = (total_pids < 16)
                ? 1
                : std::min<size_t>(total_pids / kChunkSize + 1, std::clamp<size_t>(hw ? hw : 4, 2, 8));

            if (worker_count <= 1) {
                trim_worker();
            } else {
                std::vector<std::jthread> workers;
                workers.reserve(worker_count - 1);
                for (size_t i = 1; i < worker_count; ++i) {
                    workers.emplace_back(trim_worker);
                }
                trim_worker();
            }

            report.processes_skipped +=
                static_cast<decltype(report.processes_skipped)>(skipped.load(std::memory_order_relaxed));
            report.processes_trimmed +=
                static_cast<decltype(report.processes_trimmed)>(trimmed.load(std::memory_order_relaxed));
        }
    }

    if (options.registry_cache) {
        if (reg_thread.joinable()) {
            reg_thread.join();
        }
        record_step(L"Registry Cache", reg_status);
    }
    if (options.system_file_cache) {
        if (fc_thread.joinable()) {
            fc_thread.join();
        }
        record_step(L"System File Cache", fc_status);
    }
    if (options.working_sets) {
        record_step(ws_filtered ? L"Working Sets (Filtered)" : L"Working Sets", ws_status);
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
    report.free_delta_bytes =
        static_cast<int64_t>(after.free_zero_bytes) - static_cast<int64_t>(before.free_zero_bytes);

    return report;
}

std::vector<ProcessMemoryEntry> MemoryEngine::query_top_processes(size_t max_count) const {
    if (max_count == 0) {
        return {};
    }

    const DWORD self_pid = GetCurrentProcessId();
    thread_local std::vector<DWORD> pids;
    enumerate_pids_into(pids);

    struct Candidate {
        DWORD pid = 0;
        uint64_t working_set_bytes = 0;
    };

    const size_t top_cap = std::min<size_t>(max_count + 4, 16);
    std::array<Candidate, 16> top{};
    size_t top_count = 0;

    for (DWORD pid : pids) {
        if (pid == 0 || pid == 4 || pid == self_pid) {
            continue;
        }
        UniqueHandle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
        if (!proc) {
            continue;
        }

        PROCESS_MEMORY_COUNTERS pmc{};
        pmc.cb = sizeof(pmc);
        if (!GetProcessMemoryInfo(proc.get(), &pmc, sizeof(pmc)) || pmc.WorkingSetSize == 0) {
            continue;
        }

        const uint64_t ws = static_cast<uint64_t>(pmc.WorkingSetSize);
        if (top_count == top_cap && ws <= top[top_count - 1].working_set_bytes) {
            continue;
        }

        size_t pos = top_count;
        if (pos < top_cap) {
            ++top_count;
        } else {
            pos = top_cap - 1;
        }
        while (pos > 0 && ws > top[pos - 1].working_set_bytes) {
            top[pos] = top[pos - 1];
            --pos;
        }
        top[pos] = Candidate{pid, ws};
    }

    std::vector<ProcessMemoryEntry> entries;
    entries.reserve(std::min(max_count, top_count));
    for (size_t i = 0; i < top_count && entries.size() < max_count; ++i) {
        UniqueHandle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, top[i].pid));
        if (!proc) {
            continue;
        }
        std::wstring base = query_process_basename(proc.get());
        if (base.empty()) {
            continue;
        }
        entries.push_back(ProcessMemoryEntry{
            top[i].pid,
            std::move(base),
            top[i].working_set_bytes
        });
    }
    return entries;
}

bool MemoryEngine::trim_process(DWORD pid, int64_t* reclaimed_bytes_out) const noexcept {
    if (reclaimed_bytes_out) {
        *reclaimed_bytes_out = 0;
    }
    if (pid == 0 || pid == 4) {
        return false;
    }

    UniqueHandle proc(
        OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_SET_QUOTA, FALSE, pid)
    );
    bool can_read_mem = true;
    if (!proc) {
        can_read_mem = false;
        proc = UniqueHandle(OpenProcess(PROCESS_SET_QUOTA, FALSE, pid));
    }
    if (!proc) {
        return false;
    }

    uint64_t before_ws = 0;
    if (can_read_mem) {
        PROCESS_MEMORY_COUNTERS pmc{};
        pmc.cb = sizeof(pmc);
        if (GetProcessMemoryInfo(proc.get(), &pmc, sizeof(pmc))) {
            before_ws = static_cast<uint64_t>(pmc.WorkingSetSize);
        }
    }

    if (!EmptyWorkingSet(proc.get())) {
        return false;
    }

    if (can_read_mem && reclaimed_bytes_out) {
        PROCESS_MEMORY_COUNTERS pmc{};
        pmc.cb = sizeof(pmc);
        if (GetProcessMemoryInfo(proc.get(), &pmc, sizeof(pmc))) {
            const uint64_t after_ws = static_cast<uint64_t>(pmc.WorkingSetSize);
            *reclaimed_bytes_out = static_cast<int64_t>(before_ws) - static_cast<int64_t>(after_ws);
        }
    }
    return true;
}

CleanOptions MemoryEngine::safe_preset(bool low_priority_standby_only) noexcept {
    CleanOptions opt{};
    opt.working_sets = false;
    opt.system_file_cache = false;
    opt.modified_list = false;
    opt.standby_list = true;
    opt.low_priority_standby_only = low_priority_standby_only;
    opt.combine_pages = true;
    opt.registry_cache = false;
    return opt;
}

CleanOptions MemoryEngine::standby_only_preset(bool low_priority_standby_only) noexcept {
    CleanOptions opt{};
    opt.working_sets = false;
    opt.system_file_cache = false;
    opt.modified_list = false;
    opt.standby_list = true;
    opt.low_priority_standby_only = low_priority_standby_only;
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

std::wstring MemoryEngine::query_foreground_process_name() {
    const HWND fg_hwnd = GetForegroundWindow();
    if (!fg_hwnd) {
        return {};
    }

    DWORD fg_pid = 0;
    GetWindowThreadProcessId(fg_hwnd, &fg_pid);
    if (fg_pid == 0 || fg_pid == 4 || fg_pid == GetCurrentProcessId()) {
        return {};
    }

    UniqueHandle proc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, fg_pid));
    if (!proc) {
        return {};
    }
    return query_process_basename(proc.get());
}

std::wstring MemoryEngine::to_lower_copy(std::wstring_view text) {
    std::wstring out;
    out.reserve(text.size());
    for (wchar_t ch : text) {
        out.push_back(static_cast<wchar_t>(std::towlower(static_cast<wint_t>(ch))));
    }
    return out;
}

std::wstring MemoryEngine::format_bytes(uint64_t bytes) {
    constexpr uint64_t kGiBBytes = 1024ULL * 1024ULL * 1024ULL;
    constexpr double kMiB = 1024.0 * 1024.0;
    constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
    if (bytes >= kGiBBytes) {
        return std::format(L"{:.2f} GB", static_cast<double>(bytes) / kGiB);
    }
    return std::format(L"{:.0f} MB", static_cast<double>(bytes) / kMiB);
}

std::wstring MemoryEngine::format_signed_mb(int64_t delta_bytes) {
    const int64_t mb = static_cast<int64_t>(std::llround(
        static_cast<double>(delta_bytes) / (1024.0 * 1024.0)
    ));
    if (mb >= 0) {
        return std::format(L"+{} MB", mb);
    }
    return std::format(L"{} MB", mb);
}

}  // namespace rambai
