#include "TrayTooltipFormatter.h"

#include <cstdio>

namespace {

constexpr double kBytesPerGiB = 1024.0 * 1024.0 * 1024.0;
constexpr size_t kMaxDetailChars = 28;

} // namespace

std::wstring TruncateTrayText(const std::wstring& text, size_t maxChars) {
    if (text.size() <= maxChars) return text;
    if (maxChars <= 3) return text.substr(0, maxChars);
    return text.substr(0, maxChars - 3) + L"...";
}

std::wstring FormatTrayTooltip(
    const wchar_t* versionWstr,
    const MemorySnapshot& snap,
    const GamingSafetyStatus& safety,
    int updateProgressPct)
{
    const wchar_t* ver = (versionWstr && versionWstr[0]) ? versionWstr : L"0.0.0";

    wchar_t header[80]{};
    if (updateProgressPct >= 0) {
        swprintf_s(header, L"RamBai v%s (Updating %d%%)", ver, updateProgressPct);
    } else if (safety.isPaused && safety.reason == PauseReason::PostGameCooldown) {
        swprintf_s(header, L"RamBai v%s (Cooldown %us)", ver, safety.cooldownRemainingSec);
    } else if (safety.isPaused) {
        swprintf_s(header, L"RamBai v%s (Paused)", ver);
    } else {
        swprintf_s(header, L"RamBai v%s", ver);
    }

    if (snap.totalBytes == 0) {
        return TruncateTrayText(header, kMaxTrayTooltipChars);
    }

    const double activeGb = static_cast<double>(snap.activeBytes) / kBytesPerGiB;
    wchar_t line2[80]{};
    std::wstring line3;

    if (snap.hasDetailedBreakdown) {
        const double standbyGb = static_cast<double>(snap.standbyBytes) / kBytesPerGiB;
        const double freeGb = static_cast<double>(snap.freeBytes) / kBytesPerGiB;
        swprintf_s(line2, L"Active: %.1f GB | Standby: %.1f GB", activeGb, standbyGb);

        if (safety.isPaused && !safety.detail.empty()) {
            line3 = L"Game: " + TruncateTrayText(safety.detail, kMaxDetailChars);
        } else {
            wchar_t freeBuf[32]{};
            swprintf_s(freeBuf, L"Free: %.1f GB", freeGb);
            line3 = freeBuf;
        }
    } else {
        const uint64_t avail = (snap.totalBytes > snap.activeBytes)
            ? (snap.totalBytes - snap.activeBytes)
            : 0;
        const double availGb = static_cast<double>(avail) / kBytesPerGiB;
        swprintf_s(line2, L"Active: %.1f GB | Available: %.1f GB", activeGb, availGb);

        if (safety.isPaused && !safety.detail.empty()) {
            line3 = L"Game: " + TruncateTrayText(safety.detail, kMaxDetailChars);
        }
    }

    std::wstring tip = header;
    tip += L"\n";
    tip += line2;
    if (!line3.empty()) {
        tip += L"\n";
        tip += line3;
    }

    return TruncateTrayText(tip, kMaxTrayTooltipChars);
}
