#pragma once

#include <algorithm>

namespace fo76mm::view {
    // The map is a dense full-screen layout, so above 1080p it grows half as fast as the shared Fusion UI
    // scale: 4K (shared 2.0) draws at 1.5.
    [[nodiscard]] constexpr float MapUiScale(float sharedScale) noexcept {
        return sharedScale > 1.0F ? 1.0F + (sharedScale - 1.0F) * 0.5F : sharedScale;
    }

    // The player's Interface scale over `base` (MapUiScale). It only enlarges as far as the layout still has the
    // 1280 x 720 it needs, more with larger text (`text`); a smaller screen keeps its 100%.
    [[nodiscard]] constexpr float InterfaceScale(float base, float chosen, float text, float width, float height) noexcept {
        const float fits = std::min(width / 1280.0F, height / 720.0F) / std::max(1.0F, text);
        return std::min(base * chosen, std::max(base, fits));
    }
}
