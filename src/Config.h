#pragma once

#include <string>

namespace fo76mm {
    // Read once from Data/F4SE/Plugins/FusionMap.toml. Radii are in game units.
    struct SideCarConfig {
        bool pipboyMap = false;
        std::string mOpens = "fullscreen";  // default of Map Options -> M opens
        bool  showDebugToggles = false;  // also turns on verbose marker logging
        float sightRadius      = 10000.0f;
        float discoverRadius   = 2000.0f;
        bool  liveMap          = true;
        float livePitch        = 50.0f;  // degrees below the horizon
        float liveMinHeight    = 20000.0f;  // the camera's closest approach to the ground
    };

    const SideCarConfig& Config();
}
