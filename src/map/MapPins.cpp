#include "pch.h"
#include "map/MapPins.h"
#include "map/MapRegistry.h"

#include "fusionhud/Provider.h"

namespace fo76mm {
    namespace {
        constexpr std::uint32_t kPinsRecord = 0x50494E53;

        // Must match the region MapBridge files pins under.
        std::string PlayerRegion(const RE::PlayerCharacter& player) {
            auto* cell = player.GetParentCell();
            if (!cell) return {};
            if (cell->IsInterior()) return "interior:" + std::to_string(cell->GetFormID());
            const auto* pack = MapRegistry::Get().ForWorldspace(cell->worldSpace);
            return pack ? pack->worldspace : std::string{};
        }
    }
    MapPins& MapPins::Get() { static MapPins pins; return pins; }

    void MapPins::RegisterCompass() {
        const auto* host = fusionhud::FindHost();
        if (!host) {
            spdlog::info("map pins: Fusion HUD is not loaded; pins are not marked on the compass");
            return;
        }
        FUSIONHUD_Provider provider{};
        provider.size = sizeof(provider);
        provider.name = "FusionMap";
        provider.compassMarkers = [](void*, FUSIONHUD_CompassPointSink* sink) {
            const auto* player = RE::PlayerCharacter::GetSingleton();
            if (!sink || !sink->add || !player) return;
            // Pins have no height; the player's makes the compass show horizontal distance.
            const auto& at = player->data.location;
            const auto* cell = player->GetParentCell();
            // The country's pins are kept in atlas units.
            const auto& registry = MapRegistry::Get();
            const bool country = cell && cell->IsExterior() && registry.IsCountry(registry.ForWorldspace(cell->worldSpace));
            const auto offset = country ? registry.AtlasOffset(cell->worldSpace) : std::nullopt;
            for (const auto& pin : *Get().Compass(cell ? cell->GetFormID() : 0, [&] { return PlayerRegion(*player); })) {
                const FUSIONHUD_CompassPoint point{sizeof(point), pin.x - (offset ? offset->first : 0), pin.y - (offset ? offset->second : 0), at.z, "fo4_PlayerSet", pin.name.c_str()};
                sink->add(sink->host, &point);
            }
        };
        if (host->registerProvider(&provider)) spdlog::info("map pins: pins go on Fusion HUD's compass");
        else spdlog::error("map pins: Fusion HUD refused the FusionMap provider; pins are not on the compass");
    }
    void MapPins::WriteCoSave(const F4SE::SerializationInterface* serial) {
        const auto json = Snapshot().dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
        if (serial->OpenRecord(kPinsRecord, 1)) serial->WriteRecordData(json.data(), static_cast<std::uint32_t>(json.size()));
    }
    bool MapPins::LoadRecord(const F4SE::SerializationInterface* serial, std::uint32_t type, std::uint32_t version, std::uint32_t length) {
        if (type != kPinsRecord) return false;
        if (version != 1 || length > 1024 * 1024) { spdlog::warn("Skipping map pins record v{} size {}", version, length); return true; }
        std::string json(length, '\0');
        if (serial->ReadRecordData(json.data(), length) != length || !Restore(nlohmann::json::parse(json, nullptr, false)))
            spdlog::warn("Invalid map pins record; ignoring it");
        return true;
    }
}
