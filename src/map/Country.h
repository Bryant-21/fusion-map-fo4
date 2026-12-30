#pragma once
#include <algorithm>
#include <cmath>
#include <compare>
#include <span>
#include <string_view>
#include <vector>

// The generated country between the installed worlds, as one map in atlas coordinates. Engine-free.
namespace fo76mm::country {
    inline constexpr std::string_view kImage = "atlas:";
    inline constexpr double kCell = 4096;
    inline constexpr double kPixelsPerCell = 16;

    // Atlas cells, y growing south like a picture's.
    struct Rect {
        double left = 0, top = 0, right = 0, bottom = 0;
        bool operator==(const Rect&) const = default;
    };

    // The installed worlds and the player, with room to look around. The country has no end, so a map of it stops at
    // kReach from the player.
    inline Rect Frame(std::span<const Rect> worlds, double x, double y) {
        constexpr double kMargin = 128, kReach = 768, kStep = 64;
        Rect frame{x - kMargin, y - kMargin, x + kMargin, y + kMargin};
        for (const auto& world : worlds) {
            frame.left = std::min(frame.left, world.left - kMargin / 2);
            frame.top = std::min(frame.top, world.top - kMargin / 2);
            frame.right = std::max(frame.right, world.right + kMargin / 2);
            frame.bottom = std::max(frame.bottom, world.bottom + kMargin / 2);
        }
        const auto down = [](double v) { return std::floor(v / kStep) * kStep; };
        const auto up = [](double v) { return std::ceil(v / kStep) * kStep; };
        return {down(std::max(frame.left, x - kReach)), down(std::max(frame.top, y - kReach)),
                up(std::min(frame.right, x + kReach)), up(std::min(frame.bottom, y + kReach))};
    }

    inline constexpr int kTilePixels = 256;
    inline constexpr int kFirstLevel = -1, kLastLevel = 6;  // 2^level pixels to a cell

    struct Tile {
        int level = 0, x = 0, y = 0;
        auto operator<=>(const Tile&) const = default;
        Tile Parent() const { return {level - 1, x >> 1, y >> 1}; }
    };

    inline double TileCells(int level) { return std::ldexp(kTilePixels, -level); }

    inline Rect Bounds(const Tile& tile) {
        const double side = TileCells(tile.level);
        return {tile.x * side, tile.y * side, (tile.x + 1) * side, (tile.y + 1) * side};
    }

    inline int LevelFor(double pixelsPerCell) {
        return std::clamp(static_cast<int>(std::lround(std::log2(std::max(pixelsPerCell, 0.01)))), kFirstLevel, kLastLevel);
    }

    inline std::vector<Tile> Covering(const Rect& area, int level) {
        std::vector<Tile> tiles;
        const double side = TileCells(level);
        const auto first = [&](double v) { return static_cast<int>(std::floor(v / side)); };
        const auto last = [&](double v) { return static_cast<int>(std::ceil(v / side)); };
        for (int y = first(area.top); y < last(area.bottom); ++y)
            for (int x = first(area.left); x < last(area.right); ++x) tiles.push_back({level, x, y});
        return tiles;
    }
}
