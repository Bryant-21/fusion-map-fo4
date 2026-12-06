#include "map/view/LocationFilters.h"
#include "map/view/Markers.h"

#include <algorithm>
#include <initializer_list>

namespace fo76mm::view {
    std::uint32_t LocationCategoryBit(std::string_view category) {
        for (std::size_t i = 0; i < LocationCategories.size(); ++i)
            if (category == LocationCategories[i].id) return 1U << i;
        return 0;
    }

    std::string_view ClassifyLocation(const Marker& marker) {
        if (marker.workshop) return "settlements";
        if (LocationCategoryBit(marker.locationCategory)) return marker.locationCategory;
        std::string_view symbol = marker.sym;
        if (symbol.starts_with("fo4_")) symbol.remove_prefix(4);
        const auto matches = [&](std::initializer_list<std::string_view> values) {
            return std::find(values.begin(), values.end(), symbol) != values.end();
        };
        if (matches({"Settlement", "Sanctuary", "RaiderSettlement", "VassalSettlement", "PotentialVassalSettlement",
                     "b21_Camp", "b21_SurvivalTent"})) return "settlements";
        if (matches({"City", "DiamondCity", "GoodNeighbor", "BunkerHill", "Town", "RuinsTown", "RuinsUrban", "Salem"})) return "towns";
        if (symbol == "Vault") return "vaults";
        if (matches({"Cave", "Sewer", "Metro"})) return "underground";
        if (matches({"MilitaryBase", "BOS", "Bunker", "Castle", "Minutemen", "Prydwen", "Sentinel", "Satellite",
                     "RailroadFaction", "Airfield"})) return "military";
        if (matches({"Industrial", "IndustrialDome", "IndustrialStacks", "BottlingPlant", "Quarry", "Junkyard"})) return "industry";
        if (matches({"Hospital", "PoliceStation", "School", "GovtBuilding", "FillingStation", "Office", "CustomHouse"})) return "services";
        if (matches({"Landmark", "Forest", "Farm", "PondOrLake", "SwanPond", "Graveyard", "Shipwreck", "Pier",
                     "RadioTower", "RadioactiveArea", "Church", "Observatory", "CountryClub", "DriveIn",
                     "USSConstitution", "IrishPride", "Submarine"})) return "outdoors";
        return "other";
    }

    bool MatchesLocationFilter(const Marker& marker, std::uint32_t categories) {
        return (categories & LocationCategoryBit(ClassifyLocation(marker))) != 0;
    }
}
