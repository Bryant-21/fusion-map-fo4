#pragma once

#include <cmath>
#include <optional>

namespace fo76mm::travel_time {
    // PlayerCharacter::FastTravel passes the calendar distance / (walk speed * fFastTravelSpeedMult) real seconds.
    inline std::optional<double> GameMinutes(double distance, double walkSpeed, double speedMult, double timeScale) noexcept {
        const double speed = walkSpeed * speedMult;
        if (!(walkSpeed > 0) || !(speed > 0) || !(timeScale >= 0) || !(distance >= 0)) return std::nullopt;
        const double minutes = distance / speed * timeScale / 60;
        return std::isfinite(minutes) ? std::optional{minutes} : std::nullopt;
    }
}
