#pragma once

#include "GamingSafetyDetector.h"
#include "MemoryQuery.h"

#include <cstddef>
#include <string>

constexpr size_t kMaxTrayTooltipChars = 127;

std::wstring TruncateTrayText(const std::wstring& text, size_t maxChars);

std::wstring FormatTrayTooltip(
    const wchar_t* versionWstr,
    const MemorySnapshot& snap,
    const GamingSafetyStatus& safety,
    int updateProgressPct = -1);
