#pragma once

#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fo76mm::view {
    using RegionPolygon = std::vector<std::pair<double, double>>;

    struct MapRegion {
        std::string name;
        std::vector<RegionPolygon> polygons;
    };

    struct RegionLabel {
        std::string name;
        double px = 0, py = 0, area = 0;
    };

    struct LabelBox {
        double left = 0, top = 0, right = 0, bottom = 0;
        bool Overlaps(const LabelBox& o) const { return left < o.right && right > o.left && top < o.bottom && bottom > o.top; }
    };

    // Full strength while the whole region is in view, gone once location labels have taken over.
    double RegionLabelAlpha(double relativeZoom);
    // Places a label centred on its anchor inside the safe frame: shifted in from the edges, then nudged one
    // label height up or down around labels already placed. Empty when the anchor is off screen or no spot is free.
    std::optional<LabelBox> PlaceRegionLabel(double anchorX, double anchorY, double width, double height,
                                             const LabelBox& safe, const std::vector<LabelBox>& occupied);
    std::vector<RegionLabel> BuildRegionLabels(const std::vector<MapRegion>& regions, double mapW, double mapH);
}
