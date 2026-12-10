#pragma once

#include "MemoryQuery.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cstdint>

class MemoryBarAnimator {
public:
    MemoryBarAnimator() {
        LARGE_INTEGER freq{};
        if (QueryPerformanceFrequency(&freq) && freq.QuadPart > 0) {
            invFreq_ = 1.0 / static_cast<double>(freq.QuadPart);
        }
    }

    void SetTarget(const MemorySnapshot& next, double durationSec = 0.28) {
        if (!initialized_ ||
            next.totalBytes != target_.totalBytes ||
            next.hasDetailedBreakdown != target_.hasDetailedBreakdown ||
            durationSec <= 0.0 || invFreq_ <= 0.0) {
            start_ = next;
            target_ = next;
            current_ = next;
            initialized_ = true;
            animating_ = false;
            return;
        }

        if (next.activeBytes == target_.activeBytes &&
            next.standbyBytes == target_.standbyBytes &&
            next.freeBytes == target_.freeBytes) {
            return;
        }

        start_ = current_;
        target_ = next;
        durationSec_ = durationSec;
        startTick_ = Now();
        animating_ = true;
    }

    bool Update() {
        if (!animating_) return false;

        const double elapsed = static_cast<double>(Now() - startTick_) * invFreq_;
        const double t = std::clamp(elapsed / durationSec_, 0.0, 1.0);

        if (t >= 1.0) {
            current_ = target_;
            animating_ = false;
            return false;
        }

        const double inv = 1.0 - t;
        const double ease = 1.0 - (inv * inv * inv);

        current_.totalBytes = target_.totalBytes;
        current_.hasDetailedBreakdown = target_.hasDetailedBreakdown;
        current_.activeBytes = LerpU64(start_.activeBytes, target_.activeBytes, ease);
        current_.standbyBytes = LerpU64(start_.standbyBytes, target_.standbyBytes, ease);
        current_.freeBytes = LerpU64(start_.freeBytes, target_.freeBytes, ease);
        return true;
    }

    const MemorySnapshot& Current() const { return current_; }
    const MemorySnapshot& Target() const { return target_; }
    bool IsAnimating() const { return animating_; }

private:
    static int64_t Now() {
        LARGE_INTEGER counter{};
        QueryPerformanceCounter(&counter);
        return counter.QuadPart;
    }

    static uint64_t LerpU64(uint64_t from, uint64_t to, double t) {
        const double a = static_cast<double>(from);
        const double b = static_cast<double>(to);
        const double value = a + (b - a) * t;
        return value > 0.0 ? static_cast<uint64_t>(value + 0.5) : 0;
    }

    MemorySnapshot start_{};
    MemorySnapshot target_{};
    MemorySnapshot current_{};

    double invFreq_ = 0.0;
    double durationSec_ = 0.28;
    int64_t startTick_ = 0;
    bool initialized_ = false;
    bool animating_ = false;
};
