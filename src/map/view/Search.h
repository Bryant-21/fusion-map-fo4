#pragma once

#include "map/view/Markers.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fo76mm::view {
    struct Activity {
        std::string id, name, kind, sym, description;
        bool tracked = false, owned = false, hasPoint = false;
        double px = 0, py = 0;
        std::vector<std::string> objectiveTexts;
    };

    struct SearchEntry {
        std::string name, kind, sym, hint, text;
        std::optional<std::size_t> marker;
        std::optional<std::size_t> activity;
    };

    std::string_view KindName(MarkerKind kind);
    SearchEntry MakeEntry(const Marker* marker, std::optional<std::size_t> markerIndex, const Activity* activity,
                          std::optional<std::size_t> activityIndex);
    std::vector<SearchEntry> RankedHits(std::vector<SearchEntry> entries, std::string_view query, std::size_t limit = 40);
}
