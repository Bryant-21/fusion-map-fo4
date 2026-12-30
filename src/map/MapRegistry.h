#pragma once
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "map/MapPackLoader.h"

struct FusionWorld_Region;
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
        // False with a world set: that world's map is the one to show, but the player's place on it is unknown.
        bool PlayerMapPosition(RE::TESWorldSpace*& world, RE::NiPoint3& position) const;
        const MapPack* Current() const;
        // The generated country is one map in atlas units. Its exteriors are windows onto it, each used again elsewhere, so
        // WorldForPack and MapRoot answer with one of them for all.
        bool IsCountry(const MapPack* pack) const { return pack == &country_; }
        bool IsCountry(const RE::TESWorldSpace* root) const { return root && root == countryRoot_; }
        // Fits the country's map to the installed worlds and the player.
        void FrameCountry();
        // The connected exteriors, with the one the player is in.
        std::span<const FusionWorld_Region> Regions() const;
        // What to add to a connected world's coordinates for the atlas; a window's last place while the player is indoors.
        std::optional<std::pair<double, double>> AtlasOffset(const RE::TESWorldSpace* world) const;
        void ForgetWindows() { windows_.clear(); }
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
        const MapPack* Country() const;
        void ScanWorldsOnce() const;
        std::vector<MapPack> packs_;
        mutable MapPack country_;
        mutable RE::TESWorldSpace* countryRoot_ = nullptr;
        mutable std::unordered_map<std::uint32_t, std::pair<double, double>> windows_;
        mutable std::vector<int> markerCounts_;
        mutable std::vector<bool> terrainLod_;
        std::unordered_map<std::uint32_t, std::vector<RE::ObjectRefHandle>> markerRefs_;
        std::vector<std::pair<RE::BGSLocation*, std::uint32_t>> clearable_;
    };
}
