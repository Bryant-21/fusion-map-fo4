#pragma once

namespace fo76mm::view {
    // The map is a dense full-screen layout, so above 1080p it grows half as fast as the shared Fusion UI
    // scale: 4K (shared 2.0) draws at 1.5.
    [[nodiscard]] constexpr float MapUiScale(float sharedScale) noexcept {
        return sharedScale > 1.0F ? 1.0F + (sharedScale - 1.0F) * 0.5F : sharedScale;
    }
}
