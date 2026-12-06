#pragma once

#include <cmath>

namespace fo76mm::travel_time {
    inline int EstimateMinutes(double fromX, double fromY, double toX, double toY) noexcept {
        constexpr double kWorldUnitsPerMinute = 276.9888792;
        return static_cast<int>(std::lround(
            std::hypot(fromX - toX, fromY - toY) / kWorldUnitsPerMinute));
    }
}
