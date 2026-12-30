#include "map/MapPackLoader.h"
#include "map/ImageSize.h"
#include "fusionframework/Config.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <nlohmann/json.hpp>

namespace fo76mm::MapPackLoader {
    using json = nlohmann::json;
    using fusionframework::config::Utf8;

    std::vector<view::MapRegion> ParseRegions(const std::string& jsonText, const std::string& worldspace) {
        std::vector<view::MapRegion> regions;
        try {
            const auto j = json::parse(jsonText);
            const auto regionWorld = j.value("worldspace", std::string{});
            const bool sameWorld = std::equal(regionWorld.begin(), regionWorld.end(), worldspace.begin(), worldspace.end(),
                [](char a, char b) {
                    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                });
            if (!sameWorld || !j.contains("regions")) return regions;
            for (const auto& entry : j.at("regions")) {
                view::MapRegion region{entry.at("name").get<std::string>()};
                for (const auto& points : entry.at("polygons")) {
                    view::RegionPolygon polygon;
                    for (const auto& point : points) {
                        if (!point.is_array() || point.size() != 2) return {};
                        const double x = point.at(0).get<double>(), y = point.at(1).get<double>();
                        if (!std::isfinite(x) || !std::isfinite(y)) return {};
                        polygon.emplace_back(x, y);
                    }
                    if (polygon.size() >= 3) region.polygons.push_back(std::move(polygon));
                }
                if (!region.name.empty() && !region.polygons.empty()) regions.push_back(std::move(region));
            }
        } catch (const json::exception&) { return {}; }
        return regions;
    }

    std::optional<MapPack> ParseManifest(const std::string& jsonText, const std::string& id,
                                         bool hasMarkersFile, int imgW, int imgH) {
        json j;
        try {
            j = json::parse(jsonText);
        } catch (const std::exception&) {
            return std::nullopt;
        }
        if (!j.is_object()) return std::nullopt;
        auto wsIt = j.find("worldspace");
        if (wsIt == j.end() || !wsIt->is_string() || wsIt->get<std::string>().empty())
            return std::nullopt;

        MapPack p;
        p.id = id;
        p.worldspace = wsIt->get<std::string>();
        p.title = j.value("title", p.worldspace);
        p.imageRel = j.value("image", std::string("map.png"));   // bare; LoadAll qualifies
        p.mapW = imgW;
        p.mapH = imgH;
        if (p.mapW <= 0.0 || p.mapH <= 0.0) return std::nullopt;
        p.nativeDiscovery = (j.value("discovery", std::string("native")) != "proximity");
        p.hasBakedMarkers = hasMarkersFile;

        if (auto style = j.find("markerStyle"); style != j.end() && style->is_object()) {
            if (auto scale = style->find("scale"); scale != style->end() && scale->is_number()) {
                const double value = scale->get<double>();
                if (std::isfinite(value)) p.markerScale = std::clamp(value, 0.25, 4.0);
            }
            if (auto color = style->find("color"); color != style->end() && color->is_string())
                p.markerColor = color->get<std::string>();
        }

        if (auto cit = j.find("calibration"); cit != j.end() && cit->is_object()) {
            const auto& c = *cit;
            const std::string mode = c.value("mode", std::string("mnam"));
            if (mode == "frame") {
                const int nwX = c.value("nwCellX", 0);
                const int nwY = c.value("nwCellY", 0);
                const int seX = c.value("seCellX", 0);
                const int seY = c.value("seCellY", 0);
                const double x0 = c.value("x0", 0.0);
                const double y0 = c.value("y0", 0.0);
                const double x1 = c.value("x1", p.mapW);
                const double y1 = c.value("y1", p.mapH);
                if (seX < nwX || nwY < seY || x1 <= x0 || y1 <= y0) return std::nullopt;
                p.calMode = MapPack::CalMode::Frame;
                p.affine = maptf::AffineFromCellsFrame(
                    nwX, nwY, seX, seY, x0, y0, x1, y1);
            } else if (mode == "survey") {
                p.calMode = MapPack::CalMode::Survey;
                p.surveyCenterX  = c.value("centerX", 0.0);
                p.surveyCenterY  = c.value("centerY", 0.0);
                p.surveyMaxRange = c.value("maxRange", 0.0);
                p.surveyMapPx    = c.value("mapPx", p.mapW);
                if (p.surveyMaxRange <= 0.0 || p.surveyMapPx <= 0.0) return std::nullopt;
            } else {
                p.calMode = MapPack::CalMode::Mnam;
            }
        }
        return p;
    }

    bool FrameDrawnPack(MapPack& pack, double minX, double minY, double maxX, double maxY) {
        constexpr double kCell = 4096.0, kLongSide = 4096.0, kMaxCells = 1024.0;
        if (!std::isfinite(minX) || !std::isfinite(minY) || !std::isfinite(maxX) || !std::isfinite(maxY) ||
            maxX <= minX || maxY <= minY || maxX - minX > kMaxCells * kCell || maxY - minY > kMaxCells * kCell) return false;
        const int nwX = static_cast<int>(std::floor(minX / kCell)), seY = static_cast<int>(std::floor(minY / kCell));
        const int seX = static_cast<int>(std::ceil(maxX / kCell)) - 1, nwY = static_cast<int>(std::ceil(maxY / kCell)) - 1;
        const double cellsX = seX - nwX + 1, cellsY = nwY - seY + 1;
        const double pixelsPerCell = kLongSide / std::max(cellsX, cellsY);
        pack.imageRel = std::string(kDrawnPrefix) + pack.worldspace;
        pack.mapW = cellsX * pixelsPerCell;
        pack.mapH = cellsY * pixelsPerCell;
        pack.calMode = MapPack::CalMode::Frame;
        pack.affine = maptf::AffineFromCellsFrame(nwX, nwY, seX, seY, 0, 0, pack.mapW, pack.mapH);
        return true;
    }

    std::string GameTexturePath(std::string_view icon) {
        std::string path(icon);
        std::replace(path.begin(), path.end(), '/', '\\');
        const auto startsWith = [&](std::string_view prefix) {
            return path.size() >= prefix.size() &&
                   std::equal(prefix.begin(), prefix.end(), path.begin(), [](char a, char b) {
                       return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                   });
        };
        while (!path.empty() && path.front() == '\\') path.erase(0, 1);
        if (startsWith("data\\")) path.erase(0, 5);
        if (path.empty()) return path;
        return startsWith("textures\\") ? path : "Textures\\" + path;
    }

    static std::string ManifestWorldspace(const std::string& jsonText) {
        try {
            const auto j = json::parse(jsonText);
            if (j.is_object()) return j.value("worldspace", std::string());
        } catch (const std::exception&) {}
        return {};
    }

    // A .dds beside the named image wins, as for the main image.
    static std::filesystem::path NamedImage(const std::filesystem::path& dir, const std::string& jsonText, const char* key) {
        std::string named;
        try {
            const auto j = json::parse(jsonText);
            if (auto it = j.find(key); it != j.end() && it->is_string()) named = it->get<std::string>();
        } catch (const std::exception&) {}
        const std::filesystem::path image(std::u8string(named.begin(), named.end()));
        if (image.empty() || image.filename() != image) return {};
        const auto dds = std::filesystem::path(image).replace_extension(".dds");
        if (std::filesystem::exists(dir / dds)) return dds;
        return std::filesystem::exists(dir / image) ? image : std::filesystem::path();
    }

    // FusionUI loads DDS natively, so a .dds beside the manifest's image wins.
    static std::filesystem::path PickImage(const std::filesystem::path& dir, const std::string& jsonText) {
        std::string named;
        try {
            const auto j = json::parse(jsonText);
            if (auto it = j.find("image"); it != j.end() && it->is_string()) named = it->get<std::string>();
        } catch (const std::exception&) {}
        if (!named.empty()) {
            const std::filesystem::path image(std::u8string(named.begin(), named.end()));
            const auto dds = std::filesystem::path(image).replace_extension(".dds");
            if (std::filesystem::exists(dir / dds)) return dds;
            if (std::filesystem::exists(dir / image)) return image;
        }
        for (const char* cand : { "map.dds", "map.png", "map.jpg" })
            if (std::filesystem::exists(dir / cand)) return cand;
        return {};
    }

    std::vector<MapPack> LoadAll(const std::filesystem::path& mapsRoot,
                                 const std::string& viewRelMaps,
                                 const LogFn& log,
                                 const WorldImageFn& worldImage) {
        std::vector<MapPack> out;
        std::error_code ec;
        if (!std::filesystem::is_directory(mapsRoot, ec)) {
            if (log) log("maps root not found: " + Utf8(mapsRoot));
            return out;
        }
        for (const auto& entry : std::filesystem::directory_iterator(mapsRoot, ec)) {
            if (!entry.is_directory()) continue;
            const auto dir = entry.path();
            const auto manifestPath = dir / "map.json";
            if (!std::filesystem::exists(manifestPath)) continue;
            const std::string id = Utf8(dir.filename());

            std::string jsonText;
            {
                std::ifstream in(manifestPath, std::ios::binary);
                if (!in) { if (log) log("pack '" + id + "': cannot open map.json, skipped"); continue; }
                std::ostringstream ss; ss << in.rdbuf(); jsonText = ss.str();
            }

            std::string imageRel;
            int w = 0, h = 0;
            if (const auto image = PickImage(dir, jsonText); !image.empty()) {
                imageRel = viewRelMaps + "/" + id + "/" + Utf8(image);
                if (!imgsize::Read(dir / image, w, h))
                    if (log) log("pack '" + id + "': could not read image size of " + Utf8(image));
            } else if (const auto world = worldImage ? worldImage(ManifestWorldspace(jsonText)) : std::nullopt) {
                imageRel = world->imageRel;
                w = world->width;
                h = world->height;
            } else {
                if (log) log("pack '" + id + "': no image and no worldspace map, skipped");
                continue;
            }

            const bool hasMarkers = std::filesystem::exists(dir / "markers.json") ||
                                    std::filesystem::exists(dir / "markers.js");
            auto pack = ParseManifest(jsonText, id, hasMarkers, w, h);
            if (!pack) { if (log) log("pack '" + id + "': invalid map.json, skipped"); continue; }
            pack->imageRel = imageRel;
            if (std::ifstream in(dir / "regions.json", std::ios::binary); in) {
                std::ostringstream text;
                text << in.rdbuf();
                pack->regions = ParseRegions(text.str(), pack->worldspace);
            }
            if (const auto nuke = NamedImage(dir, jsonText, "nukeImage"); !nuke.empty())
                pack->nukeImageRel = viewRelMaps + "/" + id + "/" + Utf8(nuke);

            if (log) log("pack '" + id + "' -> worldspace '" + pack->worldspace + "' image " +
                         std::to_string(w) + "x" + std::to_string(h) +
                         " discovery=" + (pack->nativeDiscovery ? "native" : "proximity") +
                         " cal=" + std::to_string(static_cast<int>(pack->calMode)));
            out.push_back(std::move(*pack));
        }
        return out;
    }
}
