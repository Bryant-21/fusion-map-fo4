#include "pch.h"
#include "Config.h"

#include "fusionframework/PluginToml.h"

namespace fo76mm {
    namespace {
        SideCarConfig load() {
            namespace cfg = fusionframework::config;
            const auto doc = cfg::LoadPluginToml("FusionMap");
            SideCarConfig c{};
            c.pipboyMap = doc.GetBool("Pipboy", "Enabled", false);
            c.mOpens = doc.GetString("Pipboy", "MOpens", "fullscreen");
            c.showDebugToggles = doc.GetBool("Debug", "ShowDebugToggles", false);
            c.sightRadius = static_cast<float>(doc.GetFloat("Discovery", "SightRadius", 10000.0));
            c.discoverRadius = static_cast<float>(doc.GetFloat("Discovery", "DiscoverRadius", 2000.0));
            c.liveMap = doc.GetBool("LiveMap", "Enabled", true);
            c.livePitch = std::clamp(static_cast<float>(doc.GetFloat("LiveMap", "Pitch", 50.0)), 15.0F, 89.0F);
            c.liveMinHeight = std::max(static_cast<float>(doc.GetFloat("LiveMap", "MinHeight", 20000.0)), 1000.0F);
            spdlog::info("config: ShowDebugToggles={} SightRadius={} DiscoverRadius={} LiveMap={} (pitch {}, min height {}) ({})",
                         c.showDebugToggles, c.sightRadius, c.discoverRadius, c.liveMap, c.livePitch, c.liveMinHeight,
                         cfg::PluginTomlPath("FusionMap").string());
            return c;
        }
    }

    const SideCarConfig& Config() {
        static const SideCarConfig c = load();
        return c;
    }
}
