#pragma once

#include "map/Topography.h"
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <stop_token>
#include <vector>

namespace fo76mm::topo {
    struct Request {
        std::string world, plugin;
        std::uint32_t object = 0;
        Bounds bounds;
        bool overview = false;
        bool operator==(const Request& other) const;
    };
    struct Raster {
        Terrain terrain;
        std::vector<std::uint8_t> rgba;
        std::size_t tiles = 0;
        std::string error;
        std::vector<std::string> skipped;  // plugins left out because they could not be read, with the reason
    };
    Raster ReadTerrain(const std::vector<std::filesystem::path>& plugins, const Request& request,
                       std::stop_token stop = {}, std::atomic<int>* progress = nullptr);
    // World height at a world position (the water surface over water), between samples; nullopt off the raster.
    std::optional<double> SampleHeight(const Raster& raster, double wx, double wy);
}
