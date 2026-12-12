#include "map/view/TravelText.h"
#include "ui/UiText.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace fo76mm::view {
    std::string ClockText(int hour, int minute, bool twelveHour) {
        if (!twelveHour) return std::format("{:02}:{:02}", hour, minute);
        return std::format("{}:{:02} {}", hour % 12 ? hour % 12 : 12, minute, hour < 12 ? i18n::Text("AM") : i18n::Text("PM"));
    }

    std::string DurationText(double minutes) {
        const auto total = static_cast<long long>(std::max(0.0, std::round(minutes)));
        return (total >= 60 ? std::to_string(total / 60) + "h " : "") + std::to_string(total % 60) + "m";
    }

    std::string DistanceText(double gameUnits) {
        const auto metres = std::lround(gameUnits * 0.0142875);
        return metres < 1000 ? std::format("{} m", metres) : std::format("{:.1f} km", metres / 1000.0);
    }

    std::string ArrivalText(const GameClock& clock, double travelMinutes) {
        if (!clock.minutes || !std::isfinite(travelMinutes)) return {};
        const auto arrival = static_cast<long long>(std::max(0.0, *clock.minutes + travelMinutes));
        const auto days = arrival / 1440;
        const auto time = ClockText(static_cast<int>(arrival % 1440 / 60), static_cast<int>(arrival % 60), clock.twelveHour);
        return days ? time + " " + i18n::Format("(+{}d)", days) : time;
    }

    std::string TravelText(const Marker& m, const VisibilityContext& ctx, const GameClock& clock) {
        if (!HasDiscoveredTravel(m, ctx) || !m.travelMin || !std::isfinite(*m.travelMin)) return {};
        const auto arrival = ArrivalText(clock, *m.travelMin);
        return DurationText(*m.travelMin) + (arrival.empty() ? "" : " \xC2\xB7 " + i18n::Format("Arrive {}", arrival));
    }
}
