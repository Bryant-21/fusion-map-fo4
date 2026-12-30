#pragma once

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace fo76mm::topo {
    struct Style {
        const char* id;
        const char* label;
        const char* description;
    };
    inline constexpr std::array<Style, 6> Styles{{
        {"topo_atlas", "Relief Atlas", "Shaded terrain, sage lowlands, warm high ground, and blue water."},
        {"topo_contours", "Paper Contours", "A pale survey sheet with brown elevation contours."},
        {"topo_survey", "Night Survey", "Luminous contours on a dark, steady survey display."},
        {"topo_slope", "Slope Study", "Cream through amber and brown shows increasing terrain slope."},
        {"topo_ocean", "Ocean Chart", "Depth bands and underwater contours reveal the seafloor."},
        {"topo_ink", "Ink Map", "Fine contours and slope hatching in a restrained field sketch."},
    }};
    int StyleIndex(std::string_view mode);
    inline constexpr std::string_view kSkyrimRelief = "skyrim_relief";
    std::string_view DefaultTerrainStyle(std::string_view world, std::string_view plugin);
    std::string CacheKey(std::string_view worldspace);

    struct Bounds {
        double left = 0, top = 0, right = 0, bottom = 0;
        bool Valid() const;
    };
    struct Terrain {
        int width = 0, height = 0;
        float minHeight = 0, maxHeight = 0, waterLevel = 0, step = 128, interval = 128;
        Bounds bounds;
        std::string image;
    };
    std::optional<Terrain> ParseTerrain(std::string_view json, std::string_view worldspace);
    Bounds Project(const Bounds& terrain, const Bounds& map, double mapWidth, double mapHeight);
}
