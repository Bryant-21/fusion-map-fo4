#pragma once
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <map>
#include <string>
#include <vector>
#include "map/MapPackLoader.h"

// Engine-free so a doctest can cover it.
namespace fo76mm::world_picker {
    struct Candidate {
        std::string image;
        int markers = 0;
        bool bakedMarkers = false;  // a map.json pack with its own markers.json, not the world's marker refs
        bool current = false;       // the player's world
        bool mapped = true;         // a map image, or a drawn map with the world's terrain LOD behind it
        bool connected = false;
    };

    // BACUP writes a map.json pack for every converted Skyrim/Starfield world, test and city worlds too, so a
    // map.json pack faces the marker test like a WRLD-image pack unless it brings its own markers.
    // A drawn map (no image) also needs terrain LOD: Starfield's 300+ one-location POI and cave worlds have a
    // marker but no LOD, while its cities, settlements and large quest worlds, and Skyrim's worlds, have both.
    inline Candidate ForPack(const MapPack& pack, int markers, bool current, bool terrainLod) {
        return {pack.imageRel, markers, pack.hasBakedMarkers, current,
                terrainLod || !pack.imageRel.starts_with(MapPackLoader::kDrawnPrefix)};
    }

    inline std::vector<std::size_t> Listed(const std::vector<Candidate>& candidates) {
        const auto imageKey = [](std::string image) {
            std::transform(image.begin(), image.end(), image.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return image;
        };
        std::map<std::string, std::size_t> bestForImage;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            if (candidates[i].bakedMarkers || candidates[i].markers <= 0 || !candidates[i].mapped) continue;
            const auto [best, inserted] = bestForImage.try_emplace(imageKey(candidates[i].image), i);
            if (!inserted && candidates[i].markers > candidates[best->second].markers) best->second = i;
        }
        std::vector<std::size_t> listed;
        for (std::size_t i = 0; i < candidates.size(); ++i) {
            const auto& c = candidates[i];
            if (c.bakedMarkers || c.current || c.connected) listed.push_back(i);
            else if (c.markers > 0 && c.mapped && bestForImage.at(imageKey(c.image)) == i) listed.push_back(i);
        }
        return listed;
    }
}
