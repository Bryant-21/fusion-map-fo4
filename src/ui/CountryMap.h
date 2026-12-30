#pragma once
#include "map/Country.h"
#include "map/MapModel.h"

#include <imgui.h>

namespace fo76mm::ui {
    class MapClient;

    inline bool IsCountry(std::string_view image) { return image == country::kImage; }

    // Where the atlas is on the screen: `at` shows the cell corner (left, top).
    struct AtlasView {
        ImVec2 at;
        double left = 0, top = 0, scale = 1;  // scale: screen pixels to a cell

        ImVec2 Screen(double x, double y) const {
            return {at.x + static_cast<float>((x - left) * scale), at.y + static_cast<float>((y - top) * scale)};
        }
    };

    // An installed world's own picture over its place in the atlas.
    void DrawInstalledWorld(MapClient& client, ImDrawList* list, const WorldState::MapRef& map, ImVec2 a, ImVec2 b);
    // The country, the installed worlds in it and the names of its towns, inside the screen rectangle. `icon`: the size of the
    // markers that are drawn over the towns, whose names go below them.
    void DrawCountryMap(MapClient& client, ImDrawList* list, const WorldState& world, const AtlasView& view, ImVec2 min, ImVec2 max, float icon = 0);
}
