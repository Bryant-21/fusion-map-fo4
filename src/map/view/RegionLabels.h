#pragma once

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

    bool RegionLabelsVisible(double relativeZoom);
    std::vector<RegionLabel> BuildRegionLabels(const std::vector<MapRegion>& regions, double mapW, double mapH);
}
