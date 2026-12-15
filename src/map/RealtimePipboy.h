#pragma once

namespace RE {
    class ButtonEvent;
}

// M or its own key raises the 1st-person left arm and its Pip-Boy screen shows the local map while the game keeps running
// (docs/REALTIME_PIPBOY_MAP_SPEC.md).
namespace fo76mm::realtime_pipboy {
    void Install();
    // Game thread, for a press that works the arm, once the map may open. False: open the full-screen map instead.
    bool HandleMapKey();
    // The arm is raising, up or lowering.
    bool Raised();
    bool Lowering();
    // Game thread, while raised: true when the button is the glance's (it lowers the arm or is blocked).
    bool OnButton(const RE::ButtonEvent& event);
    // Puts everything back at once (loads, new game, forced closes).
    void Reset();
}
