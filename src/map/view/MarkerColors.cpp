#include "map/view/MarkerColors.h"

#include <algorithm>
#include <cctype>
#include <mutex>

namespace fo76mm::view {
    namespace {
        std::mutex mutex;
        MarkerColorSets loaded;
    }

    std::optional<Rgb> MarkerSetColor(const MarkerColorSet& set, const Marker& marker) {
        std::string type = marker.sym;
        std::ranges::transform(type, type.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const auto find = [](const auto& map, const std::string& key) -> std::optional<Rgb> {
            const auto it = map.find(key);
            return it == map.end() ? std::nullopt : std::optional(it->second);
        };
        if (const auto color = find(set.types, type)) return color;
        for (const std::string_view game : {"fo4_", "fo76_", "skyrim_", "fnv_", "sf_", "b21_"})
            if (type.starts_with(game))
                if (const auto color = find(set.types, type.substr(game.size()))) return color;
        if (const auto color = find(set.categories, std::string(ClassifyLocation(marker)))) return color;
        return set.fallback;
    }

    void SetMarkerColorSets(MarkerColorSets sets) {
        std::scoped_lock lock(mutex);
        loaded = std::move(sets);
    }

    MarkerColorSets GetMarkerColorSets() {
        std::scoped_lock lock(mutex);
        return loaded;
    }

    std::shared_ptr<const MarkerColorSet> FindMarkerColorSet(std::string_view id) {
        if (id.empty()) return nullptr;
        std::scoped_lock lock(mutex);
        const auto it = std::ranges::find_if(loaded, [&](const auto& set) { return set->id == id; });
        return it == loaded.end() ? nullptr : *it;
    }
}
