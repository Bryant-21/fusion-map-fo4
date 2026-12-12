#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace fo76mm::outdoor_door {
    inline constexpr double kRescanTravel = 512;
    // A quest can point at the door's position without naming the door.
    inline constexpr double kSameSpot = 64;

    struct Inputs {
        std::vector<std::uint32_t> loaded;
        double x = 0, y = 0, radius = 0;
    };

    struct Door {
        std::uint32_t handle = 0;
        double x = 0, y = 0;  // parent map, game units
    };

    struct QuestTarget {
        std::uint32_t handle = 0;
        double x = 0, y = 0;
        bool onDoor = false;
    };

    inline bool NeedsRescan(const Inputs& last, const Inputs& now) {
        return last.radius != now.radius || last.loaded != now.loaded || std::hypot(now.x - last.x, now.y - last.y) >= kRescanTravel;
    }

    // `linkedCell` is 0 while the far cell is not loaded.
    inline bool LeadsElsewhere(std::uint32_t linkedDoor, std::uint32_t cell, std::uint32_t linkedCell) {
        return linkedDoor != 0 && linkedCell != cell;
    }

    inline bool InRange(const Inputs& player, double x, double y) {
        return std::hypot(x - player.x, y - player.y) <= player.radius;
    }

    inline bool ReplacedByQuest(const Door& door, std::span<const QuestTarget> targets) {
        return std::ranges::any_of(targets, [&](const QuestTarget& target) {
            return target.handle == door.handle ||
                   (target.onDoor && std::hypot(target.x - door.x, target.y - door.y) <= kSameSpot);
        });
    }
}
