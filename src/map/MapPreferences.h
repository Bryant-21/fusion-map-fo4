#pragma once
#include "map/view/Palette.h"
#include "map/view/LocationFilters.h"
#include "map/view/QuestList.h"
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

    // "icon" keeps the map's own NPC icons.
    inline constexpr std::string_view kMinimapActorShapes[]{"icon", "dot", "arrow", "diamond", "square"};

    // Sides in pixels of the Realistic style's whole-world render.
    inline constexpr int kRealisticSizes[]{4096, 8192, 16384};

    inline nlohmann::json NormalizeMapPreferences(const nlohmann::json& source) {
        nlohmann::json result{{"friendly", true}, {"neutral", true}, {"enemies", true}, {"companions", true},
            {"corpses", true}, {"vendors", true},
            {"legendaryOnly", false}, {"detectedOnly", false}, {"actorRadius", 8192},
            {"textSize", 1.0}, {"interfaceScale", 1.0}, {"alternateColors", false}, {"clusters", true}, {"legend", false},
            {"questMarkerPreview", true}, {"paidTravel", false}, {"travelCostMultiplier", 1.0}, {"travelFromAllInteriors", false}, {"survivalFastTravel", false}, {"instantFastTravel", false}, {"arrowQuestNames", false}, {"colorblindPalette", "off"},
            {"questTab", "all"}, {"questSort", "tracked"}, {"questArt", true},
            {"uiColor", "hud"}, {"workshopMode", "standard"}, {"mOpens", "fullscreen"},
            {"glanceRange", 12288.0}, {"glanceRealistic", false}, {"glanceHold", false}, {"pauseGame", true}, {"twelveHourClock", false}, {"fogOfWar", false}, {"interiorDoors", false}, {"outdoorDoors", false}, {"outdoorDoorRange", 4096.0}, {"townNames", false},
            {"realisticSize", 8192}, {"characterInfo", false}, {"worldSwitcher", true},
            {"minimap", false}, {"minimapRealistic", false}, {"minimapShape", "circle"}, {"minimapStyle", "standard"}, {"glanceStyle", "auto"}, {"minimapX", 1.0}, {"minimapY", 0.0},
            {"minimapSize", 260.0}, {"minimapRange", 8192.0}, {"minimapInteriorRange", 4096.0}, {"minimapBorder", "hud"},
            {"minimapNorthUp", false}, {"minimapOpacity", 1.0}, {"minimapIconScale", 1.0},
            {"minimapEnemyShape", "icon"}, {"minimapFriendlyShape", "icon"}, {"minimapCompanionShape", "icon"},
            {"minimapQuestEdge", "inside"}, {"minimapSightOnly", false}, {"minimapEnemiesInCombat", false},
            {"teamMap", true}, {"teamMinimap", true}, {"travelingVendors", false},
            {"iconEnemyColor", ""}, {"iconFriendlyColor", ""}, {"iconCompanionColor", ""},
            {"iconQuestColor", ""}, {"iconPlayerColor", ""},
            {"recordTrail", true}, {"showTrail", true}, {"trailInterval", 5},
            {"trailAllSessions", false}, {"showSupplyLines", true}, {"untrackedQuests", true}, {"enemyLevels", "off"},
            {"locationCategories", view::AllLocationCategories}, {"savedLocationCategories", view::AllLocationCategories}};
        if (!source.is_object()) return result;
        for (auto& [key, value] : result.items()) {
            if (!source.contains(key)) continue;
            if (value.is_boolean() && source[key].is_boolean()) value = source[key];
            if (key == "interfaceScale" && source[key].is_number()) {
                const double number = source[key];
                if (std::isfinite(number)) value = std::clamp(number, 0.7, 1.5);
            }
            if (key == "minimapShape" && source[key].is_string() &&
                (source[key] == "square" || source[key] == "circle" || source[key] == "rounded")) value = source[key];
            if ((key == "minimapStyle" || key == "glanceStyle") && source[key].is_string()) {
                const auto style = source[key].get<std::string>();
                if (style == "auto" || IsLocalMapStyle(style)) value = style;
            }
            if (key == "minimapBorder" && source[key].is_string() &&
                (source[key] == "hud" || source[key] == "black" || source[key] == "off")) value = source[key];
            if ((key == "minimapX" || key == "minimapY" || key == "minimapSize" || key == "minimapRange" || key == "minimapInteriorRange") &&
                source[key].is_number()) {
                const double number = source[key];
                const bool range = key.ends_with("Range");
                if (std::isfinite(number)) value = std::clamp(number, key == "minimapSize" ? 160.0 : range ? 1024.0 : 0.0,
                    key == "minimapSize" ? 480.0 : range ? 16384.0 : 1.0);
            }
            if ((key == "minimapOpacity" || key == "minimapIconScale") && source[key].is_number()) {
                const double number = source[key];
                if (std::isfinite(number)) value = key == "minimapOpacity" ? std::clamp(number, 0.1, 1.0) : std::clamp(number, 0.5, 2.0);
            }
            if (key.ends_with("Shape") && key != "minimapShape" && source[key].is_string() &&
                std::ranges::contains(kMinimapActorShapes, source[key].get<std::string>())) value = source[key];
            if (key == "minimapQuestEdge" && source[key].is_string() &&
                (source[key] == "inside" || source[key] == "on" || source[key] == "outside")) value = source[key];
            // "" follows the map's own colors.
            if (key.starts_with("icon") && key.ends_with("Color") && source[key].is_string()) {
                const auto color = source[key].get<std::string>();
                if (color.empty() || view::ParseColor(color)) value = color;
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
            if (key == "realisticSize" && source[key].is_number_integer() && std::ranges::contains(kRealisticSizes, source[key].get<std::int64_t>()))
                value = source[key];
            if (key == "outdoorDoorRange" && source[key].is_number()) {
                const double number = source[key];
                if (std::isfinite(number)) value = std::clamp(number, 1024.0, 8192.0);
            }
            // Quarter steps keep the fare exact: 60 x 1.1 is 66.000...01 in a double and would round up to 67.
            if (key == "travelCostMultiplier" && source[key].is_number()) {
                const double number = source[key];
                if (std::isfinite(number)) value = std::clamp(std::round(number * 4) / 4, 1.0, 10.0);
            }
            if (key == "enemyLevels" && source[key].is_string() &&
                (source[key] == "off" || source[key] == "tooltips" || source[key] == "map")) value = source[key];
            if ((key == "questTab" || key == "questSort") && source[key].is_string()) {
                const auto choice = source[key].get<std::string>();
                if (std::ranges::contains(key == "questTab" ? view::quests::Tabs : view::quests::Sorts, choice)) value = choice;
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
        // Saves from before the Neutral switch had one switch for both.
        if (!source.contains("neutral")) result["neutral"] = result["friendly"];
        return result;
    }
}
