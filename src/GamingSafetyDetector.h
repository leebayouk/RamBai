#pragma once

#include "GamingSafetyConfig.h"

#include <cstdint>
#include <string>

enum class PauseReason {
    None,
    ManualPause,
    FullscreenApi,
    BorderlessFullscreen,
    ExcludedProcess,
    PostGameCooldown
};

struct GamingSafetyStatus {
    bool isPaused = false;
    PauseReason reason = PauseReason::None;
    std::wstring detail;
    uint32_t cooldownRemainingSec = 0;
};

class GamingSafetyDetector {
public:
    void SetManualPause(bool paused);
    bool IsManualPaused() const;
    void ResetCooldown();

    GamingSafetyStatus Evaluate(
        const GamingSafetyConfig& config,
        bool scanBackgroundProcesses = true);

private:
    bool manualPaused_ = false;
    uint64_t lastActiveTickMs_ = 0;
    std::wstring lastMatchedDetail_;
};
