#pragma once

#include "map/TerrainSource.h"
#include <memory>

namespace fo76mm::topo {
    void ConfigureRuntime(std::vector<std::filesystem::path> plugins);
    bool RuntimeConfigured();
    std::shared_ptr<const Raster> RequestTerrain(const Request& request);
    int TerrainProgress();
}
