#pragma once

#include "map/view/LiveCamera.h"

#include <memory>
#include <optional>
#include <string>

// Drives FO4's dormant world-map mode (WorldCameraMode, Skyrim's map), which draws the whole world from its LOD with
// the live weather; the map draws its markers and chrome over that frame.
namespace fo76mm::live {
    struct Lens {
        std::string pack;          // the map pack the engine is in map mode for
        view::LiveLens lens;
        bool ready = false;        // the camera holds a pose the map asked for, over attached map LOD
    };

    // Render thread: the lens while the engine is in map mode, else null. Map mode that fails (no transition, no
    // map LOD within a few seconds) is left at once and the pack keeps the drawn map until the map closes.
    std::shared_ptr<const Lens> Current();
    // Render thread: the world camera's projection for the frame being drawn.
    bool ReadProjection(view::LiveProjection& projection);
    // Render thread, each frame the full-screen map draws: show `pack` live (empty: not live), at `pose` once
    // framed. The game thread enters or leaves map mode to match.
    void Request(const std::string& pack, const std::optional<view::LivePose>& pose);
    // Game thread, as the map opens: `pack` is about to show live, if it can.
    void Expect(const std::string& pack);
    // Render thread: the map has just opened and `pack` is not live yet, so its drawn map would only flash by.
    bool Expected(const std::string& pack);
    // Game thread, when the map closes: back to the normal world, camera, sky and HUD, and failed packs may try again.
    void Leave();
    // Plugin load: while live, the LOD chunks under the screen's bottom corners pass the engine's 2D quick cull.
    void Install();
}
