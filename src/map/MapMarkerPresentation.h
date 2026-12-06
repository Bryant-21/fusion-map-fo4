#pragma once

#include <cstdint>
#include <algorithm>
#include <cmath>
#include <nlohmann/json.hpp>
#include <string_view>

namespace fo76mm::map_marker {
    inline std::string DynamicSymbol(std::string_view id, std::string_view requested) {
        if (id == "b21_camp" || id.starts_with("b21_camp_")) return "b21_Camp";
        if (id == "b21_survival_tent") return "b21_SurvivalTent";
        return std::string(requested);
    }

    inline bool IsOwnedDynamicSymbol(std::string_view symbol) {
        return symbol == "b21_Camp" || symbol == "b21_SurvivalTent";
    }

    inline bool MergeDynamicLocation(nlohmann::json& markers, const std::string& name,
                                      double px, double py, const std::string& symbol = {}) {
        for (auto& marker : markers) {
            const auto id = marker.value("id", std::string{});
            if (id.empty() || id.front() == '~' || !marker.value("kind", std::string{}).empty() ||
                marker.value("name", std::string{}) != name ||
                std::abs(marker.at("px").get<double>() - px) > 0.01 ||
                std::abs(marker.at("py").get<double>() - py) > 0.01) continue;
            // Keep the engine identity and travel flags when a plugin also publishes this location.
            marker["st"] = std::max(1, marker.value("st", 0));
            if (!symbol.empty()) marker["sym"] = symbol;
            return true;
        }
        return false;
    }

    constexpr std::uint8_t ResolveLocationState(bool engineVisible,
                                                bool pipboyVisible,
                                                bool travelable) noexcept {
        if (!engineVisible && !pipboyVisible) return 0;
        return travelable ? 2 : 1;
    }
}
