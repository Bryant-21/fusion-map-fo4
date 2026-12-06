#pragma once
#include <nlohmann/json.hpp>
#include <cmath>

namespace fo76mm::map_overlay {
    inline bool InBounds(double x, double y, double width, double height) {
        return std::isfinite(x) && std::isfinite(y) && x >= 0 && y >= 0 && x <= width && y <= height;
    }

    inline bool Contains(const nlohmann::json& polygon, double x, double y) {
        bool inside = false;
        for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
            const double ax = polygon[j][0], ay = polygon[j][1];
            const double bx = polygon[i][0], by = polygon[i][1];
            const double cross = (x - ax) * (by - ay) - (y - ay) * (bx - ax);
            if (std::abs(cross) < 0.001 && x >= std::min(ax, bx) && x <= std::max(ax, bx) &&
                y >= std::min(ay, by) && y <= std::max(ay, by)) return true;
            if ((ay > y) != (by > y) && x < (bx - ax) * (y - ay) / (by - ay) + ax) inside = !inside;
        }
        return inside;
    }

    inline bool Valid(const nlohmann::json& data) {
        if (!data.is_object()) return false;
        const auto number = [](const nlohmann::json& value) {
            return value.is_number() && std::isfinite(value.get<double>()) && std::abs(value.get<double>()) <= 1.0e7;
        };
        if (!data.contains("zones") || !data["zones"].is_array() || data["zones"].size() > 64 ||
            !data.contains("exclusions") || !data["exclusions"].is_array() || data["exclusions"].size() > 64) return false;
        for (const auto& zone : data["zones"]) {
            if (!zone.is_object() || !zone.contains("x") || !zone.contains("y") || !zone.contains("radius") ||
                !number(zone["x"]) || !number(zone["y"]) || !number(zone["radius"]) || zone["radius"].get<double>() <= 0) return false;
            if (zone.contains("label") && (!zone["label"].is_string() || zone["label"].get_ref<const std::string&>().size() > 256)) return false;
        }
        for (const auto& polygon : data["exclusions"]) {
            if (!polygon.is_array() || polygon.size() < 3 || polygon.size() > 128) return false;
            for (const auto& point : polygon)
                if (!point.is_array() || point.size() != 2 || !number(point[0]) || !number(point[1])) return false;
        }
        return true;
    }
}
