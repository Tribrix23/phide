#pragma once

#include <d2d1.h>
#include <algorithm>
#include <string>
#include <windows.h>

namespace phide::ui {

/**
 * @struct TooltipAnimState
 * @brief Shared hover-dwell + smooth fade-in + fast fade-out state for custom Direct2D tooltips.
 *
 * - Waits `dwellMs` (default 450ms) while hovered on the same target before starting fade-in.
 * - Smoothly fades in over `fadeInSec` (default 0.18s).
 * - Quickly fades out over `fadeOutSec` (default 0.08s) when the pointer leaves.
 */
struct TooltipAnimState {
    int          targetId       = -1;
    bool         isHovered      = false;
    ULONGLONG    hoverStartTick = 0;
    ULONGLONG    lastStepTick   = 0;
    float        alpha          = 0.0f;
    D2D1_RECT_F  lastRect{};
    std::wstring lastText;
    int          lastTargetId   = -1;

    static constexpr ULONGLONG kDwellMs   = 450ULL;
    static constexpr float     kFadeInSec = 0.18f;
    static constexpr float     kFadeOutSec = 0.08f;

    void Reset() noexcept {
        targetId = -1;
        isHovered = false;
        hoverStartTick = 0;
        lastStepTick = 0;
        alpha = 0.0f;
        lastText.clear();
    }

    /// Call during mouse-move/hover update when the hovered target changes or stays active.
    void SetTarget(int nextTargetId) noexcept {
        const ULONGLONG now = GetTickCount64();
        if (nextTargetId >= 0) {
            if (!isHovered || targetId != nextTargetId) {
                targetId = nextTargetId;
                isHovered = true;
                hoverStartTick = now;
                lastStepTick = now;
                // If switching directly between adjacent icons, restart dwell cleanly
                alpha = 0.0f;
            }
        } else {
            if (isHovered) {
                isHovered = false;
                lastStepTick = now;
            }
        }
    }

    /// Advances animation state; returns true if alpha changed and a repaint is needed.
    bool Update(ULONGLONG nowMs) noexcept {
        if (lastStepTick == 0) lastStepTick = nowMs;
        float dt = static_cast<float>(nowMs >= lastStepTick ? (nowMs - lastStepTick) : 0ULL) / 1000.0f;
        lastStepTick = nowMs;
        dt = (std::clamp)(dt, 0.0f, 0.05f);

        if (isHovered) {
            if (nowMs - hoverStartTick >= kDwellMs) {
                if (alpha < 1.0f) {
                    alpha = (std::min)(1.0f, alpha + dt / kFadeInSec);
                    return true;
                }
                return false;
            }
            // Still dwelling before fade-in starts: NeedsTimer() keeps the timer alive without forcing repaints.
            return false;
        } else {
            if (alpha > 0.0f) {
                alpha = (std::max)(0.0f, alpha - dt / kFadeOutSec);
                if (alpha <= 0.001f) {
                    alpha = 0.0f;
                    targetId = -1;
                }
                return true;
            }
            return false;
        }
    }

    [[nodiscard]] bool NeedsTimer() const noexcept {
        return (isHovered && alpha < 1.0f) || (!isHovered && alpha > 0.0f);
    }

    [[nodiscard]] bool ShouldDraw() const noexcept {
        return alpha > 0.01f;
    }
};

} // namespace phide::ui
