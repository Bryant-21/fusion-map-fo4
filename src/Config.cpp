#include "pch.h"
#include "Config.h"

#include "fusionframework/PluginToml.h"

namespace fo76mm {
    namespace {
        constexpr unsigned char kShipped[] = {
#include "FusionMap.toml.h"
        };

        SideCarConfig load() {
            namespace cfg = fusionframework::config;
            static cfg::Store store{ cfg::PluginTomlPath("FusionMap"), { reinterpret_cast<const char*>(kShipped), sizeof(kShipped) } };
            const auto doc = store.Load();
            SideCarConfig c{};
            c.pipboyMap = doc.GetBool("Pipboy", "Enabled", true);
            c.mOpens = doc.GetString("Pipboy", "MOpens", "fullscreen");
            c.showDebugToggles = doc.GetBool("Debug", "ShowDebugToggles", false);
            c.sightRadius = static_cast<float>(doc.GetFloat("Discovery", "SightRadius", 10000.0));
            c.discoverRadius = static_cast<float>(doc.GetFloat("Discovery", "DiscoverRadius", 2000.0));
            c.liveMap = doc.GetBool("LiveMap", "Enabled", true);
            c.livePitch = std::clamp(static_cast<float>(doc.GetFloat("LiveMap", "Pitch", 50.0)), 15.0F, 89.0F);
            c.liveMinHeight = std::max(static_cast<float>(doc.GetFloat("LiveMap", "MinHeight", 20000.0)), 1000.0F);
            spdlog::info("config: ShowDebugToggles={} SightRadius={} DiscoverRadius={} LiveMap={} (pitch {}, min height {}) ({})",
                         c.showDebugToggles, c.sightRadius, c.discoverRadius, c.liveMap, c.livePitch, c.liveMinHeight,
                         cfg::Utf8(cfg::PluginTomlPath("FusionMap")));
            return c;
        }
    }

    const SideCarConfig& Config() {
        static const SideCarConfig c = load();
        return c;
    }
}
