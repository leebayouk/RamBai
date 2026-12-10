#pragma once

#include <cstdint>

struct MemorySnapshot {
    uint64_t totalBytes = 0;
    uint64_t activeBytes = 0;
    uint64_t standbyBytes = 0;
    uint64_t freeBytes = 0;
    bool hasDetailedBreakdown = false;
};

bool EnableMemoryListPrivilege();
bool QueryMemorySnapshot(MemorySnapshot& out);
