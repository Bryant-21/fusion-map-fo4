#pragma once

#include "map/view/Palette.h"

#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace fo76mm::view {
    // A player's colour file (map/MarkerColorFiles.h).
    struct MarkerColorSet {
        std::string id, name;  // id: the file name without its extension
        std::unordered_map<std::string, Rgb> types;       // lowercase
        std::unordered_map<std::string, Rgb> categories;  // LocationCategories ids
        std::optional<Rgb> fallback;
    };
    using MarkerColorSets = std::vector<std::shared_ptr<const MarkerColorSet>>;

    // No value: the marker keeps its automatic colour.
    std::optional<Rgb> MarkerSetColor(const MarkerColorSet& set, const Marker& marker);

    // Any thread.
    void SetMarkerColorSets(MarkerColorSets sets);
    MarkerColorSets GetMarkerColorSets();
    std::shared_ptr<const MarkerColorSet> FindMarkerColorSet(std::string_view id);
}
