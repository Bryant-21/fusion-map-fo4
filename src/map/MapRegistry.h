#pragma once
#include <filesystem>
#include <string>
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
    private:
        const MapPack* DirectForWorldspace(RE::TESWorldSpace* ws) const;
        void ScanWorldsOnce() const;
        std::vector<MapPack> packs_;
        mutable std::vector<int> markerCounts_;
        mutable std::vector<bool> terrainLod_;
    };
}
