#include "pch.h"
#include "map/EnemyLevels.h"

#include <format>

namespace fo76mm::enemy_level {
    namespace {
        constexpr std::uint32_t kNoZone = 0x1E;  // NoZoneZone: as if there were no zone

        const RE::BGSEncounterZone* LocationZone(const RE::BGSLocation* location) {
            for (int depth = 0; location && depth < 32; ++depth, location = location->parentLoc)
                if (location->zone) return location->zone;
            return nullptr;
        }

        const RE::BGSEncounterZone* ZoneAt(const RE::TESWorldSpace& world, int x, int y) {
            const RE::BGSLocation* location = nullptr;
            const auto key = static_cast<std::uint32_t>(x) << 16 | (static_cast<std::uint32_t>(y) & 0xFFFF);
            if (const auto found = world.locationMap.find(key); found != world.locationMap.end()) location = found->second;
            if (!location) location = world.location;
            if (!location && world.encounterZone && world.encounterZone->GetFormID() != kNoZone) location = world.encounterZone->data.location;
            if (const auto* zone = LocationZone(location)) return zone;
            return world.encounterZone ? world.encounterZone : LocationZone(world.location);
        }
    }

    Reader::Reader() {
        if (auto* player = RE::PlayerCharacter::GetSingleton()) player_ = std::max(1, static_cast<int>(player->GetLevel()));
        auto* settings = RE::GameSettingCollection::GetSingleton();
        if (!settings) return;
        if (const auto* scaling = settings->GetSetting("fLevelScalingMult")) scaling_ = scaling->GetFloat();
        if (!std::isfinite(scaling_)) scaling_ = 1;
        for (int band = 1; band <= Bands; ++band) {
            const auto* min = settings->GetSetting(std::format("uDefaultLevelZone{:02}min", band));
            const auto* max = settings->GetSetting(std::format("uDefaultLevelZone{:02}max", band));
            const auto value = [](const RE::Setting& setting) { return static_cast<int>(std::min(setting.GetUInt(), 65535u)); };
            if (min && max) bands_[band - 1] = {value(*min), value(*max)};
        }
    }

    std::optional<int> Reader::At(const RE::TESWorldSpace& world, int x, int y) const {
        const auto* zone = ZoneAt(world, x, y);
        if (zone && zone->GetFormID() != kNoZone)
            return ZoneLevel({zone->gameData.zoneLevel, static_cast<std::uint8_t>(zone->data.minLevel),
                static_cast<std::uint8_t>(zone->data.maxLevel), zone->data.flags.all(RE::ENCOUNTER_ZONE_DATA::FLAG::kMatchPCBelowMin)},
                player_, scaling_);
        const Grid grid{world.lvlDataCellStartX, world.lvlDataCellStartY, static_cast<std::uint8_t>(world.lvlDataCellWidthX),
            static_cast<std::uint8_t>(world.lvlDataCellWidthY), reinterpret_cast<const std::uint8_t*>(world.lvlDataCellA)};
        const int band = grid.Band(x, y);
        if (!band || !bands_[band - 1]) return std::nullopt;
        return BandLevel(band, bands_[band - 1]->first, bands_[band - 1]->second, player_);
    }
}
