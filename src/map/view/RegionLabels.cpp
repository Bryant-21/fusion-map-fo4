#include "map/view/RegionLabels.h"

#include <algorithm>
#include <cmath>

namespace fo76mm::view {
    namespace {
        bool Contains(const RegionPolygon& polygon, double x, double y) {
            bool inside = false;
            for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
                const auto [ax, ay] = polygon[j];
                const auto [bx, by] = polygon[i];
                if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax) inside = !inside;
            }
            return inside;
        }

        RegionLabel LabelFor(const std::string& name, const RegionPolygon& polygon) {
            RegionLabel label{name};
            if (polygon.size() < 3) return label;
            double twiceArea = 0, cx = 0, cy = 0;
            for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
                const auto [ax, ay] = polygon[j];
                const auto [bx, by] = polygon[i];
                if (!std::isfinite(bx) || !std::isfinite(by)) return label;
                const double cross = ax * by - bx * ay;
                twiceArea += cross;
                cx += (ax + bx) * cross;
                cy += (ay + by) * cross;
            }
            if (std::abs(twiceArea) < 0.001) return label;
            label.area = std::abs(twiceArea) / 2;
            label.px = cx / (3 * twiceArea);
            label.py = cy / (3 * twiceArea);
            if (Contains(polygon, label.px, label.py)) return label;

            // A concave region's centroid can be outside it. Use the widest interior span at that latitude.
            std::vector<double> intersections;
            for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
                const auto [ax, ay] = polygon[j];
                const auto [bx, by] = polygon[i];
                if ((ay > label.py) != (by > label.py))
                    intersections.push_back(ax + (bx - ax) * (label.py - ay) / (by - ay));
            }
            std::sort(intersections.begin(), intersections.end());
            double widest = 0;
            for (std::size_t i = 1; i < intersections.size(); i += 2) {
                const double width = intersections[i] - intersections[i - 1];
                if (width > widest) {
                    widest = width;
                    label.px = (intersections[i] + intersections[i - 1]) / 2;
                }
            }
            if (widest == 0) label.area = 0;
            return label;
        }
    }

    double RegionLabelAlpha(double relativeZoom) {
        constexpr double kFull = 2, kGone = 4;
        if (!std::isfinite(relativeZoom)) return 0;
        return std::clamp((kGone - relativeZoom) / (kGone - kFull), 0.0, 1.0);
    }

    std::optional<LabelBox> PlaceRegionLabel(double anchorX, double anchorY, double width, double height,
                                             const LabelBox& safe, const std::vector<LabelBox>& occupied) {
        if (anchorX < safe.left || anchorX > safe.right || anchorY < safe.top || anchorY > safe.bottom) return std::nullopt;
        if (width > safe.right - safe.left || height > safe.bottom - safe.top) return std::nullopt;
        for (const double nudge : {0.0, -height, height}) {
            LabelBox box{anchorX - width / 2, anchorY + nudge - height / 2, 0, 0};
            box.left = std::clamp(box.left, safe.left, safe.right - width);
            box.top = std::clamp(box.top, safe.top, safe.bottom - height);
            box.right = box.left + width;
            box.bottom = box.top + height;
            if (std::none_of(occupied.begin(), occupied.end(), [&](const LabelBox& o) { return box.Overlaps(o); })) return box;
        }
        return std::nullopt;
    }

    std::vector<RegionLabel> BuildRegionLabels(const std::vector<MapRegion>& regions, double mapW, double mapH) {
        std::vector<RegionLabel> labels;
        if (!(mapW > 0) || !(mapH > 0)) return labels;
        for (const auto& region : regions) {
            if (region.name.empty()) continue;
            RegionLabel largest{region.name};
            for (const auto& polygon : region.polygons) {
                auto label = LabelFor(region.name, polygon);
                if (label.area > largest.area) largest = std::move(label);
            }
            if (!(largest.area > 0) || largest.px < 0 || largest.py < 0 ||
                largest.px > mapW || largest.py > mapH) continue;
            auto same = std::find_if(labels.begin(), labels.end(), [&](const RegionLabel& old) { return old.name == largest.name; });
            if (same == labels.end()) labels.push_back(std::move(largest));
            else if (largest.area > same->area) *same = std::move(largest);
        }
        std::sort(labels.begin(), labels.end(), [](const RegionLabel& a, const RegionLabel& b) {
            return a.area != b.area ? a.area > b.area : a.name < b.name;
        });
        return labels;
    }
}
