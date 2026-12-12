#pragma once

#include "map/view/Markers.h"

#include <cstddef>
#include <functional>
#include <vector>

namespace fo76mm::view {
    // Indices of the places the map shows, by name or nearest first (unknown distances last).
    std::vector<std::size_t> LocationRows(const std::vector<Marker>& markers, const VisibilityContext& ctx, bool nearest,
                                          const std::function<bool(const Marker&)>& include);
}
