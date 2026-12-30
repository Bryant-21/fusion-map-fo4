#pragma once

#include <string>

namespace fo76mm::ui {
    // Posts to the game thread.
    void Native(std::string name, std::string payload = {});
    // Any thread: B21_Teams' team HUD portrait of a member, 128 x 128 straight-alpha RGBA into `rgba` (may be null).
    // Returns its revision, 0 for none.
    std::uint64_t TeamPortrait(std::uint32_t formID, std::uint8_t* rgba);
}
