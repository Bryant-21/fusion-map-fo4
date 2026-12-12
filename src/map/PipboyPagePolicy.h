#pragma once

#include <cmath>
#include <cstdint>
#include <optional>

namespace fo76mm::pipboy_page {
    inline constexpr std::uint32_t kMapPage = 3, kWorldTab = 0;

    // Movies store x and y in twentieths of a pixel and round scales, so a value rarely reads back as written.
    inline constexpr double kPositionStep = 0.05, kScaleStep = 1e-4;

    inline bool Stale(std::optional<double> current, double wanted, double step) {
        return !current || !(std::abs(*current - wanted) <= step);
    }
}
