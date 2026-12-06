#pragma once
#include <algorithm>
#include <cmath>

namespace fo76mm::nearby_actor {
    inline int LegendaryStars(float b21Rank, float convertedRank, bool tagged) {
        // B21 marks actors rolled as non-legendary with -1.
        if (std::isfinite(b21Rank) && b21Rank < 0) return 0;
        for (const float rank : {b21Rank, convertedRank}) {
            if (std::isfinite(rank) && rank >= 1) return static_cast<int>(std::min(rank, 5.0F));
        }
        return tagged ? 1 : 0;
    }
}
