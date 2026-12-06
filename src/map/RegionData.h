#pragma once

#include "map/view/RegionLabels.h"

namespace RE { class TESWorldSpace; }

namespace fo76mm {
    std::vector<view::MapRegion> ReadMapRegions(RE::TESWorldSpace* world);
}
