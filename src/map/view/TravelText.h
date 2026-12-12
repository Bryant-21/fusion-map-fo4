#pragma once

#include "map/view/Markers.h"

#include <optional>
#include <string>

namespace fo76mm::view {
    struct GameClock {
        std::optional<double> minutes;  // into the game day; empty when the calendar could not be read
        bool twelveHour = false;
    };

    std::string ClockText(int hour, int minute, bool twelveHour);
    std::string DurationText(double minutes);
    std::string DistanceText(double gameUnits);
    std::string ArrivalText(const GameClock& clock, double travelMinutes);  // empty without a clock
    // "1h 20m", then " · " and the arrival time. Empty for a place the player cannot travel to yet.
    std::string TravelText(const Marker& m, const VisibilityContext& ctx, const GameClock& clock);
}
