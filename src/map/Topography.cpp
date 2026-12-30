#include "map/Topography.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <nlohmann/json.hpp>

namespace fo76mm::topo {
    int StyleIndex(std::string_view mode) {
        for (int i = 0; i < static_cast<int>(Styles.size()); ++i)
            if (mode == Styles[i].id) return i;
        return -1;
    }

    std::string_view DefaultTerrainStyle(std::string_view world, std::string_view plugin) {
        const auto same = [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); };
        if (std::ranges::equal(world, std::string_view{"Tamriel"}, same) &&
            std::ranges::equal(plugin, std::string_view{"Skyrim.esm"}, same)) return kSkyrimRelief;
        return Styles[0].id;
    }

    std::string CacheKey(std::string_view worldspace) {
        if (worldspace.empty() || worldspace.size() > 128) return {};
        std::string key;
        for (unsigned char c : worldspace) {
            if (!std::isalnum(c) && c != '_' && c != '-') return {};
            key.push_back(static_cast<char>(std::tolower(c)));
        }
        return key;
    }

    bool Bounds::Valid() const {
        return std::isfinite(left) && std::isfinite(top) && std::isfinite(right) && std::isfinite(bottom) &&
               left < right && bottom < top;
    }

    std::optional<Terrain> ParseTerrain(std::string_view text, std::string_view worldspace) {
        try {
            const auto j = nlohmann::json::parse(text);
            const auto key = CacheKey(worldspace);
            if (key.empty() || CacheKey(j.at("world").get<std::string>()) != key) return std::nullopt;
            Terrain t;
            t.width = j.at("width").get<int>();
            t.height = j.at("height").get<int>();
            t.step = j.at("step").get<float>();
            t.minHeight = j.at("minHeight").get<float>();
            t.maxHeight = j.at("maxHeight").get<float>();
            t.waterLevel = j.at("waterLevel").get<float>();
            t.interval = j.value("defaultInterval", 128.0F);
            t.bounds.left = j.at("left").get<double>();
            t.bounds.top = j.at("top").get<double>();
            if (t.width < 2 || t.height < 2 || t.width > 4097 || t.height > 4097 ||
                !std::isfinite(t.step) || t.step <= 0 || !std::isfinite(t.minHeight) ||
                !std::isfinite(t.maxHeight) || t.minHeight > t.maxHeight ||
                !std::isfinite(t.waterLevel) || !std::isfinite(t.interval) || t.interval < 8 || t.interval > 4096)
                return std::nullopt;
            t.bounds.right = t.bounds.left + (t.width - 1) * static_cast<double>(t.step);
            t.bounds.bottom = t.bounds.top - (t.height - 1) * static_cast<double>(t.step);
            if (!t.bounds.Valid()) return std::nullopt;
            t.image = "terrain/" + key + "/terrain.png";
            return t;
        } catch (const nlohmann::json::exception&) {
            return std::nullopt;
        }
    }

    Bounds Project(const Bounds& terrain, const Bounds& map, double mapWidth, double mapHeight) {
        const double sx = mapWidth / (map.right - map.left), sy = mapHeight / (map.top - map.bottom);
        return {(terrain.left - map.left) * sx, (map.top - terrain.top) * sy,
                (terrain.right - map.left) * sx, (map.top - terrain.bottom) * sy};
    }
}
