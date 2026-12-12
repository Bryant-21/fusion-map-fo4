#pragma once
#include "pch.h"
#include "map/EnemyLevel.h"

#include <array>
#include <optional>
#include <utility>

namespace fo76mm::enemy_level {
    // The game's expected enemy levels as they are now. Game thread; make one per pass.
    class Reader {
    public:
        Reader();
        int Player() const { return player_; }
        // By cell coordinates. No value where enemies match the player.
        // shortcut: ignores a cell's own zone, which the game knows only for loaded cells (one outdoor cell in
        // Fallout4.esm has one); locations carry the rest.
        std::optional<int> At(const RE::TESWorldSpace& world, int x, int y) const;

    private:
        int player_ = 1;
        double scaling_ = 1;
        std::array<std::optional<std::pair<int, int>>, Bands> bands_;
    };

    inline constexpr double CellSize = 4096;
    inline int CellOf(double coordinate) { return static_cast<int>(std::floor(coordinate / CellSize)); }
}
