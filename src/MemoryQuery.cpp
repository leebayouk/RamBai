#include "MemoryQuery.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>

namespace {

constexpr ULONG kSystemMemoryListInformation = 80;

struct SYSTEM_MEMORY_LIST_INFORMATION {
    ULONG_PTR ZeroPageCount;
    ULONG_PTR FreePageCount;
    ULONG_PTR ModifiedPageCount;
    ULONG_PTR ModifiedNoWritePageCount;
    ULONG_PTR BadPageCount;
    ULONG_PTR PageCountByPriority[8];
    ULONG_PTR RepurposedPagesByPriority[8];
    ULONG_PTR ModifiedPageCountPageFile;
};

using NtQuerySystemInformationFn = LONG(NTAPI*)(
    ULONG SystemInformationClass,
    PVOID SystemInformation,
    ULONG SystemInformationLength,
    PULONG ReturnLength);

struct QueryContext {
    NtQuerySystemInformationFn ntQuerySystemInfo = nullptr;
    uint64_t pageSize = 4096;

    QueryContext() {
        SYSTEM_INFO si{};
        GetSystemInfo(&si);
        if (si.dwPageSize > 0) {
            pageSize = static_cast<uint64_t>(si.dwPageSize);
        }

        if (HMODULE ntdll = GetModuleHandleW(L"ntdll.dll")) {
            ntQuerySystemInfo = reinterpret_cast<NtQuerySystemInformationFn>(
                GetProcAddress(ntdll, "NtQuerySystemInformation"));
        }
    }
};

const QueryContext& GetQueryContext() {
    static const QueryContext ctx;
    return ctx;
}

} // namespace

bool EnableMemoryListPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        return false;
    }

    LUID luid{};
    bool enabled = false;
    if (LookupPrivilegeValueW(nullptr, SE_PROFILE_SINGLE_PROCESS_NAME, &luid)) {
        TOKEN_PRIVILEGES tp{};
        tp.PrivilegeCount = 1;
        tp.Privileges[0].Luid = luid;
        tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;

        SetLastError(ERROR_SUCCESS);
        if (AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr) &&
            GetLastError() == ERROR_SUCCESS) {
            enabled = true;
        }
    }

    CloseHandle(token);
    return enabled;
}

bool QueryMemorySnapshot(MemorySnapshot& out) {
    out = MemorySnapshot{};

    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (!GlobalMemoryStatusEx(&mem) || mem.ullTotalPhys == 0) {
        return false;
    }

    const uint64_t total = mem.ullTotalPhys;
    const uint64_t avail = std::min(mem.ullAvailPhys, total);
    const uint64_t active = total - avail;

    out.totalBytes = total;
    out.activeBytes = active;

    const QueryContext& ctx = GetQueryContext();
    if (ctx.ntQuerySystemInfo) {
        SYSTEM_MEMORY_LIST_INFORMATION listInfo{};
        ULONG retLen = 0;
        const LONG status = ctx.ntQuerySystemInfo(
            kSystemMemoryListInformation,
            &listInfo,
            sizeof(listInfo),
            &retLen);

        if (status >= 0) {
            uint64_t standbyPages = 0;
            for (int i = 0; i < 8; ++i) {
                standbyPages += static_cast<uint64_t>(listInfo.PageCountByPriority[i]);
            }

            const uint64_t rawStandby = standbyPages * ctx.pageSize;
            out.standbyBytes = std::min(rawStandby, avail);
            out.freeBytes = avail - out.standbyBytes;
            out.hasDetailedBreakdown = true;
            return true;
        }
    }

    out.standbyBytes = 0;
    out.freeBytes = avail;
    out.hasDetailedBreakdown = false;
    return true;
}
