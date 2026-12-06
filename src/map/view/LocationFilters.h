#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace fo76mm::view {
    struct Marker;
    struct LocationCategory { const char* id; const char* label; };
    inline constexpr std::array<LocationCategory, 9> LocationCategories{{
        {"settlements", "Settlements / homes"}, {"towns", "Towns / cities"}, {"vaults", "Vaults"},
        {"underground", "Caves / underground"}, {"military", "Military"}, {"industry", "Industry"},
        {"services", "Civic / services"}, {"outdoors", "Outdoors / landmarks"}, {"other", "Other / custom"}
    }};
    inline constexpr std::uint32_t AllLocationCategories = (1U << LocationCategories.size()) - 1;
    std::uint32_t LocationCategoryBit(std::string_view category);
    std::string_view ClassifyLocation(const Marker& marker);
    bool MatchesLocationFilter(const Marker& marker, std::uint32_t categories);
}
