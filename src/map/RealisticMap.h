#pragma once

#include "map/TerrainSource.h"
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace fo76mm::realistic {
    struct Image {
        std::filesystem::path path;
        topo::Bounds bounds;
        std::string status;
        std::string signature;
    };
    void Configure(std::vector<std::filesystem::path> plugins, std::filesystem::path data,
                   std::filesystem::path cache, std::filesystem::path renderer);
    std::shared_ptr<const Image> RequestWorld(const topo::Request& request);
    void Rebake(const topo::Request& request);
}
