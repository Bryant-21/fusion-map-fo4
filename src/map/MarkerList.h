#pragma once

#include "map/BakedMarkers.h"
#include "map/MapModel.h"

#include <vector>

namespace fo76mm {
    // Live world markers (baked-catalog icons where the pack has them), then activity targets and nearby NPCs once
    // setActivities arrived (they replace the world's quest markers), then the region's pins, then this world's live
    // markers (they replace its dynamic ones).
    std::vector<view::Marker> MergeMarkers(const WorldState& world, const std::vector<BakedMarker>& baked,
                                           const std::vector<Pin>& pins, const ActivitiesState* activities = nullptr,
                                           const LiveMarkersState* live = nullptr,
                                           const std::vector<view::Marker>* actors = nullptr);

    // Lists in draw order, each rebuilt only when its own source changes.
    struct LocalMarkers {
        std::vector<view::Marker> places, actors, pins;
        // True when `actors` was rebuilt. `model.world` must be set.
        bool Sync(const MapState& model);

    private:
        std::shared_ptr<const WorldState> world_;
        std::shared_ptr<const ActivitiesState> activities_;
        std::shared_ptr<const std::vector<view::Marker>> actorSource_;
        std::shared_ptr<const std::vector<Pin>> pinSource_;
    };

    // Public events exist only on the Appalachia map.
    bool EventsAvailable(const WorldState& world);
}
