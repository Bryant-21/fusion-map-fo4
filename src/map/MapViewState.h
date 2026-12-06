#pragma once

#include "map/UiSettingsFile.h"

#include <cmath>
#include <filesystem>
#include <nlohmann/json.hpp>

namespace fo76mm::map_view {
    inline bool Valid(const nlohmann::json& view) {
        if (!view.is_object() || view.size() != 3) return false;
        for (const auto* key : {"x", "y", "zoom"})
            if (!view.contains(key) || !view[key].is_number() || !std::isfinite(view[key].get<double>())) return false;
        return view["x"] >= 0 && view["x"] <= 1 && view["y"] >= 0 && view["y"] <= 1 &&
            view["zoom"] >= 1 && view["zoom"] <= 4096;
    }

    inline std::string Section(const std::string& region) {
        if (region.empty() || region.size() > 128 || region.find_first_of("[]\r\n\0", 0, 5) != std::string::npos) return {};
        return ui_settings::Table("MapView", region);
    }

    inline nlohmann::json Load(const std::filesystem::path& path, const std::string& region) {
        const auto section = Section(region);
        if (section.empty()) return nullptr;
        const auto document = ui_settings::Read(path);
        const auto x = document.TryGetFloat(section, "x");
        const auto y = document.TryGetFloat(section, "y");
        const auto zoom = document.TryGetFloat(section, "zoom");
        if (!x || !y || !zoom) return nullptr;
        const nlohmann::json view{{"x", *x}, {"y", *y}, {"zoom", *zoom}};
        return Valid(view) ? view : nlohmann::json(nullptr);
    }

    // "Show on map" layers, saved as booleans in [Map.Layers]. Missing keys stay on.
    inline constexpr const char* kLayerNames[]{"locations", "quests", "actors", "events", "zones"};

    inline nlohmann::json LoadLayers(const std::filesystem::path& path) {
        const auto document = ui_settings::Read(path);
        nlohmann::json layers = nlohmann::json::object();
        for (const auto* name : kLayerNames) layers[name] = document.GetBool("Map.Layers", name, true);
        return layers;
    }

    inline bool SaveLayers(const std::filesystem::path& path, const nlohmann::json& layers) {
        if (!layers.is_object()) return false;
        for (const auto* name : kLayerNames) {
            const auto it = layers.find(name);
            if (it == layers.end() || !it->is_boolean()) return false;
        }
        return ui_settings::Update(path, [&](ui_settings::cfg::Document& document) {
            for (const auto* name : kLayerNames) document.Set("Map.Layers", name, layers[name].get<bool>());
        });
    }

    inline bool Save(const std::filesystem::path& path, const std::string& region, const nlohmann::json& view) {
        const auto section = Section(region);
        if (section.empty() || !Valid(view)) return false;
        return ui_settings::Update(path, [&](ui_settings::cfg::Document& document) {
            for (const auto* key : {"x", "y", "zoom"}) document.Set(section, key, view[key].get<double>());
        });
    }
}
