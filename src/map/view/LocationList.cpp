#include "map/view/LocationList.h"

#include <algorithm>

namespace fo76mm::view {
    std::vector<std::size_t> LocationRows(const std::vector<Marker>& markers, const VisibilityContext& ctx, bool nearest,
                                          const std::function<bool(const Marker&)>& include) {
        std::vector<std::size_t> rows;
        for (std::size_t i = 0; i < markers.size(); ++i) {
            const auto& m = markers[i];
            if (m.kind == MarkerKind::Location && m.sym != "fo4_Door" && m.id != PowerArmorId && !m.name.empty() && IsShown(m, ctx) && include(m))
                rows.push_back(i);
        }
        std::ranges::stable_sort(rows, [&](std::size_t left, std::size_t right) {
            const auto &a = markers[left], &b = markers[right];
            if (nearest && a.distance != b.distance) return a.distance && (!b.distance || *a.distance < *b.distance);
            return a.name < b.name;
        });
        return rows;
    }
}
