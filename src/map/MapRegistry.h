#pragma once
#include <filesystem>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "map/MapPackLoader.h"

namespace RE { class TESWorldSpace; class NiPoint3; }

namespace fo76mm {
    // The root world plus every world that borrows its map through kMap parenting.
    std::vector<RE::TESWorldSpace*> MapWorldspaces(RE::TESWorldSpace* root);

    class MapRegistry {
    public:
        static MapRegistry& Get();
        void Init(const std::filesystem::path& mapsRoot, const std::string& viewRelMaps);
        const MapPack* ForWorldspace(RE::TESWorldSpace* ws) const;
        RE::TESWorldSpace* MapRoot(RE::TESWorldSpace* ws) const;
        RE::TESWorldSpace* WorldForPack(const MapPack* pack) const;
        std::vector<const MapPack*> AvailableMaps() const;
        bool PlayerMapPosition(RE::TESWorldSpace*& world, RE::NiPoint3& position) const;
        const MapPack* Current() const;
        // Game thread. Both are cached until the next loading screen.
        const std::vector<RE::ObjectRefHandle>& MarkerRefs(RE::TESWorldSpace* world);
        // LocTypeClearable locations with the FormID of their world map marker.
        const std::vector<std::pair<RE::BGSLocation*, std::uint32_t>>& Clearable();
        void ForgetMarkers() {
            markerRefs_.clear();
            clearable_.clear();
        }
    private:
        const MapPack* DirectForWorldspace(RE::TESWorldSpace* ws) const;
        void ScanWorldsOnce() const;
        std::vector<MapPack> packs_;
        mutable std::vector<int> markerCounts_;
        mutable std::vector<bool> terrainLod_;
        std::unordered_map<std::uint32_t, std::vector<RE::ObjectRefHandle>> markerRefs_;
        std::vector<std::pair<RE::BGSLocation*, std::uint32_t>> clearable_;
    };
}
