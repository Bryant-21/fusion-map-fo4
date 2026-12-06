#pragma once
#include <optional>

namespace fo76mm::survival_travel {
    // nsPipboyMenu::CheckHardcoreFastTravel (OG and AE alike): in Survival, while HC_Rule_NoFastTravel is set (or missing),
    // only destinations on HC_FastTravelAllowedList may be reached, except from a mount (vertibird).
    constexpr bool AllowsFastTravel(bool survival, std::optional<float> noFastTravelRule, bool listed, bool onMount) {
        return !survival || onMount || (noFastTravelRule && *noFastTravelRule == 0.0f) || listed;
    }
}
