#pragma once

#include "map/BakedMarkers.h"
#include "map/MapModel.h"

#include <vector>

namespace fo76mm {
    // Live world markers (baked-catalog icons where the pack has them), then activity targets and nearby NPCs once
    // setActivities arrived (they replace the world's quest markers), then the region's pins.
    std::vector<view::Marker> MergeMarkers(const WorldState& world, const std::vector<BakedMarker>& baked,
                                           const std::vector<Pin>& pins, const ActivitiesState* activities = nullptr);
    // Public events exist only on the Appalachia map.
    bool EventsAvailable(const WorldState& world);
}
