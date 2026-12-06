#pragma once
#include <cstdint>

namespace fo76mm::map_cell {
    // CELL.DATA bit 2 permits interior travel but forbids exterior travel.
    constexpr bool AllowsFastTravel(std::uint16_t flags) {
        return ((flags & 1) != 0) == ((flags & 4) != 0);
    }
}
