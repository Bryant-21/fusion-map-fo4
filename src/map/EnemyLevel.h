#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>

namespace fo76mm::enemy_level {
    struct Zone {
        int locked = 0;  // 0: not locked yet
        int min = 0, max = 0;  // max 0: none
        bool matchBelowMin = false;
    };

    // No value where the zone only follows the player.
    inline std::optional<int> ZoneLevel(const Zone& zone, int player, double scaling) {
        if (zone.locked > 0) return zone.locked;
        if (zone.min <= 1 && zone.max == 0 && scaling == 1.0) return std::nullopt;
        int level = player;
        if (player >= zone.min) level = static_cast<int>((player - zone.min) * scaling + zone.min);
        else if (!zone.matchBelowMin) level = zone.min;
        if (zone.max > 0) level = std::min(level, zone.max);
        return std::max(level, 1);
    }

    inline constexpr int Bands = 9;

    // A worldspace's level bands, one byte a cell from its northwest corner; 0 is no band.
    struct Grid {
        int west = 0, north = 0, width = 0, height = 0;
        const std::uint8_t* cells = nullptr;

        int Band(int x, int y) const {
            const int column = x - west, row = north - y;
            if (!cells || column < 0 || row < 0 || column >= width || row >= height) return 0;
            return std::min<int>(cells[row * width + column], Bands);
        }
    };

    inline int BandLevel(int band, int min, int max, int player) {
        if (band < Bands) player = std::min(player, max);
        return std::max({player, min, 1});
    }

    enum class Danger : std::uint8_t { Low, Even, High };
    inline Danger Compare(int level, int player) {
        return level >= player + 5 ? Danger::High : level <= player - 5 ? Danger::Low : Danger::Even;
    }
}
