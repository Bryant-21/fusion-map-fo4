#pragma once
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include "map/MapTransform.h"
#include "map/view/RegionLabels.h"

namespace fo76mm {
    struct MapPack {
        std::string id;  // the pack's folder name, UTF-8
        std::string worldspace;  // WRLD EditorID to match (case-insensitive)
        std::string title;
        std::string imageRel;    // UTF-8, relative to the plugin asset dir ("maps/commonwealth/map.dds"), or a
                                 // game file ("game:Textures\\...") read through the archives
        std::string nukeImageRel; // optional same-frame image shown while targeting a nuke (map.json "nukeImage")
        double      mapW = 0.0;  // image pixel size
        double      mapH = 0.0;
        bool        nativeDiscovery = true;  // false => proximity + baked markers
        bool        hasBakedMarkers = false;
        double      markerScale = 0.75;
        std::string markerColor;
        std::vector<view::MapRegion> regions;

        enum class CalMode { Mnam, Frame, Survey };
        CalMode       calMode = CalMode::Mnam;
        maptf::Affine affine{};  // valid when calMode==Frame (precomputed); Mnam fills at runtime
        // survey params (calMode==Survey)
        double surveyCenterX = 0.0, surveyCenterY = 0.0, surveyMaxRange = 0.0, surveyMapPx = 0.0;
    };

    namespace MapPackLoader {
        // Pure, RE-free and filesystem-free (unit-tested). nullopt for invalid JSON or no 'worldspace'. imgW/imgH
        // default the frame x1/y1 and survey mapPx; imageRel stays the bare manifest file name for LoadAll to qualify.
        std::optional<MapPack> ParseManifest(const std::string& jsonText, const std::string& id,
                                             bool hasMarkersFile, int imgW, int imgH);
        std::vector<view::MapRegion> ParseRegions(const std::string& jsonText, const std::string& worldspace);

        // A logging sink keeps the filesystem scanner RE-free (no spdlog).
        using LogFn = std::function<void(const std::string&)>;

        inline constexpr std::string_view kGameFilePrefix = "game:";
        // imageRel of a pack with no image file: the terrain renderer draws its map at runtime.
        inline constexpr std::string_view kDrawnPrefix = "drawn:";

        // Skyrim and Starfield WRLDs carry no ICON or MNAM: frame the world on its object bounds (NAM0/NAM9, world
        // units) for the terrain renderer. False when the bounds are unusable.
        bool FrameDrawnPack(MapPack& pack, double minX, double minY, double maxX, double maxY);

        struct WorldImage {
            std::string imageRel;   // kGameFilePrefix + archive-relative path
            int width = 0;
            int height = 0;
        };
        using WorldImageFn = std::function<std::optional<WorldImage>(const std::string& worldspace)>;

        // WRLD ICON paths are relative to Textures\ ("Interface\Pip-Boy\WorldMap_d.dds"); returns
        // the Data-relative path the resource system opens, or "" for an empty ICON.
        std::string GameTexturePath(std::string_view icon);

        // Skips malformed packs. viewRelMaps (e.g. "maps") builds MapPack::imageRel. A pack folder without an image
        // takes its worldspace's own map from worldImage, so map.json can be calibration only.
        std::vector<MapPack> LoadAll(const std::filesystem::path& mapsRoot,
                                     const std::string& viewRelMaps,
                                     const LogFn& log = {},
                                     const WorldImageFn& worldImage = {});
    }
}
