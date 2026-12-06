#pragma once
#include "map/view/Palette.h"
#include "map/view/LocationFilters.h"
#include "map/Topography.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>

namespace fo76mm {
    inline bool IsLocalMapStyle(std::string_view style) {
        return style == "standard" || style == "realistic" || style == "live" ||
               std::ranges::contains(topo::Styles, style, [](const auto& s) { return std::string_view(s.id); });
    }

    // "auto" follows the full-screen Map Style, whose image styles draw the map image. Live auto-follows as
    // Realistic: a small map's live capture is only the grey loaded grid. Live stays a choice of its own.
    inline std::string_view LocalMapStyle(std::string_view choice, std::string_view mapMode) {
        if (choice == "auto" && mapMode == "live") return "realistic";
        const auto style = choice == "auto" ? mapMode : choice;
        return IsLocalMapStyle(style) ? style : "standard";
    }

    inline nlohmann::json NormalizeMapPreferences(const nlohmann::json& source) {
        nlohmann::json result{{"friendly", true}, {"enemies", true}, {"companions", true},
            {"corpses", true}, {"vendors", true},
            {"legendaryOnly", false}, {"detectedOnly", false}, {"actorRadius", 8192},
            {"textSize", 1.0}, {"alternateColors", false}, {"clusters", true}, {"legend", false},
            {"questMarkerPreview", true}, {"paidTravel", false}, {"travelFromAllInteriors", false}, {"survivalFastTravel", false}, {"arrowQuestNames", false}, {"colorblindPalette", "off"},
            {"uiColor", "hud"}, {"workshopMode", "standard"}, {"mOpens", "fullscreen"},
            {"glanceRange", 12288.0}, {"glanceRealistic", false}, {"pauseGame", true}, {"fogOfWar", false}, {"interiorDoors", false}, {"townNames", false},
            {"minimap", false}, {"minimapRealistic", false}, {"minimapShape", "circle"}, {"minimapStyle", "standard"}, {"glanceStyle", "auto"}, {"minimapX", 1.0}, {"minimapY", 0.0},
            {"minimapSize", 260.0}, {"minimapRange", 8192.0}, {"minimapBorder", "hud"},
            {"recordTrail", true}, {"showTrail", true}, {"trailInterval", 5},
            {"trailAllSessions", false}, {"showSupplyLines", true},
            {"locationCategories", view::AllLocationCategories}, {"savedLocationCategories", view::AllLocationCategories}};
        if (!source.is_object()) return result;
        for (auto& [key, value] : result.items()) {
            if (!source.contains(key)) continue;
            if (value.is_boolean() && source[key].is_boolean()) value = source[key];
            if (key == "minimapShape" && source[key].is_string() &&
                (source[key] == "square" || source[key] == "circle" || source[key] == "rounded")) value = source[key];
            if ((key == "minimapStyle" || key == "glanceStyle") && source[key].is_string()) {
                const auto style = source[key].get<std::string>();
                if (style == "auto" || IsLocalMapStyle(style)) value = style;
            }
            if (key == "minimapBorder" && source[key].is_string() &&
                (source[key] == "hud" || source[key] == "black" || source[key] == "off")) value = source[key];
            if ((key == "minimapX" || key == "minimapY" || key == "minimapSize" || key == "minimapRange") && source[key].is_number()) {
                const double number = source[key];
                if (std::isfinite(number)) value = std::clamp(number, key == "minimapSize" ? 160.0 : key == "minimapRange" ? 1024.0 : 0.0,
                    key == "minimapSize" ? 480.0 : key == "minimapRange" ? 16384.0 : 1.0);
            }
            if ((key == "locationCategories" || key == "savedLocationCategories") && source[key].is_number_unsigned() &&
                source[key].get<std::uint64_t>() <= view::AllLocationCategories) value = source[key];
            if (key == "trailInterval" && source[key].is_number()) {
                const auto seconds = source[key].get<double>();
                if (std::isfinite(seconds)) value = std::clamp(std::round(seconds), 1.0, 60.0);
            }
            if (key == "colorblindPalette" && source[key].is_string()) {
                if (const auto* palette = view::FindColorblindPalette(source[key].get<std::string>())) value = palette->id;
            }
            if (key == "uiColor" && source[key].is_string()) {
                const auto color = source[key].get<std::string>();
                if (color == "hud" || color == "pipboy" || view::ParseColor(color)) value = color;
            }
            if (key == "mOpens" && source[key].is_string() &&
                (source[key] == "fullscreen" || source[key] == "pipboy" || source[key] == "standard")) value = source[key];
            if (key == "glanceRange" && source[key].is_number()) {
                const double number = source[key];
                if (std::isfinite(number)) value = std::clamp(number, 2048.0, 16384.0);
            }
            if (key == "workshopMode" && source[key].is_string() &&
                (source[key] == "standard" || source[key] == "expanded")) value = source[key];
            if ((key == "actorRadius" || key == "textSize") && source[key].is_number()) {
                const auto number = source[key].get<double>();
                if (std::isfinite(number)) value = std::clamp(number, key == "actorRadius" ? 4096.0 : 1.0, key == "actorRadius" ? 16384.0 : 1.4);
            }
        }
        // Saves from before the style list stored Live as the "Render outdoor terrain" switch.
        if (!source.contains("minimapStyle") && source.contains("minimapRendered") && source["minimapRendered"] == true)
            result["minimapStyle"] = "live";
        return result;
    }
}
