#pragma once

#include <algorithm>
#include <cmath>

namespace fo76mm::view {
    inline int ReputationMeterFrame(double progress) {
        if (!std::isfinite(progress)) return 1;
        return std::clamp(static_cast<int>(std::ceil(std::clamp(progress, 0.0, 1.0) * 201.0)), 1, 201);
    }
}
