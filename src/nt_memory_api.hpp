#pragma once

#include <windows.h>

#include <cstdint>

namespace rambai::nt {

using NtStatus = LONG;

constexpr bool nt_success(NtStatus status) noexcept {
    return status >= 0;
}

enum class SystemInformationClass : ULONG {
    SystemMemoryListInformation = 80,
    SystemFileCacheInformationEx = 81,
    SystemCombinePhysicalMemoryInformation = 130,
    SystemRegistryReconciliationInformation = 155
};

enum class SystemMemoryListCommand : ULONG {
    MemoryCaptureAccessedBits = 0,
    MemoryCaptureAndResetAccessedBits = 1,
    MemoryEmptyWorkingSets = 2,
    MemoryFlushModifiedList = 3,
    MemoryPurgeStandbyList = 4,
    MemoryPurgeLowPriorityStandbyList = 5
};

struct SystemMemoryListInformation {
    SIZE_T zero_page_count;
    SIZE_T free_page_count;
    SIZE_T modified_page_count;
    SIZE_T modified_no_write_page_count;
    SIZE_T bad_page_count;
    SIZE_T page_count_by_priority[8];
    SIZE_T repurposed_pages_by_priority[8];
    SIZE_T modified_page_count_page_file;
};

struct SystemFileCacheInformation {
    SIZE_T current_size;
    SIZE_T peak_size;
    ULONG page_fault_count;
    SIZE_T minimum_working_set;
    SIZE_T maximum_working_set;
    SIZE_T current_size_including_transition_in_pages;
    SIZE_T peak_size_including_transition_in_pages;
    ULONG transition_repurpose_count;
    ULONG flags;
};

struct MemoryCombineInformationEx {
    HANDLE handle;
    ULONG_PTR pages_combined;
    ULONG flags;
};

#if defined(_WIN64)
static_assert(sizeof(SystemMemoryListInformation) == 22 * sizeof(SIZE_T));
static_assert(sizeof(SystemFileCacheInformation) == 0x40);
static_assert(sizeof(MemoryCombineInformationEx) == 0x18);
#endif

using NtQuerySystemInformationFn = NtStatus(NTAPI*)(
    SystemInformationClass info_class,
    PVOID buffer,
    ULONG buffer_length,
    PULONG return_length
);

using NtSetSystemInformationFn = NtStatus(NTAPI*)(
    SystemInformationClass info_class,
    PVOID buffer,
    ULONG buffer_length
);

struct NtApiTable {
    NtQuerySystemInformationFn query_sys_info = nullptr;
    NtSetSystemInformationFn set_sys_info = nullptr;

    bool init() noexcept {
        HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
        if (!ntdll) {
            return false;
        }
        query_sys_info = reinterpret_cast<NtQuerySystemInformationFn>(
            GetProcAddress(ntdll, "NtQuerySystemInformation")
        );
        set_sys_info = reinterpret_cast<NtSetSystemInformationFn>(
            GetProcAddress(ntdll, "NtSetSystemInformation")
        );
        return query_sys_info != nullptr && set_sys_info != nullptr;
    }
};

inline bool enable_privilege(const wchar_t* privilege_name) noexcept {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }

    LUID luid{};
    bool ok = false;
    if (LookupPrivilegeValueW(nullptr, privilege_name, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

        SetLastError(ERROR_SUCCESS);
        if (AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr)) {
            ok = (GetLastError() == ERROR_SUCCESS);
        }
    }

    CloseHandle(token);
    return ok;
}

inline bool is_process_elevated() noexcept {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) {
        return false;
    }
    TOKEN_ELEVATION elevation{};
    DWORD returned = 0;
    bool elevated = false;
    if (GetTokenInformation(token, TokenElevation, &elevation, sizeof(elevation), &returned)) {
        elevated = (elevation.TokenIsElevated != 0);
    }
    CloseHandle(token);
    return elevated;
}

}  // namespace rambai::nt
