#pragma once

#include "fusionui/Texture.h"
#include <cstdint>
#include <vector>

namespace fo76mm::interior {
    struct Surface {
        std::uint32_t cell = 0;
        double left = 0, top = 0, width = 0, height = 0;
        int pixelsX = 0, pixelsY = 0;
        bool exterior = false;
        bool realistic = false;
        // Exterior: the loaded cell grid, the only land the capture draws (world units, top > bottom).
        double loadedLeft = 0, loadedTop = 0, loadedRight = 0, loadedBottom = 0;
        // Interior: the heights between its floors (map/InteriorFloors.h), and the floor drawn (-1: all of them).
        std::vector<float> floorCuts;
        int floor = -1;
    };

    void Install();
    bool Available();
    void Request(std::uint32_t cell, double exteriorRange = 0, bool realistic = false, bool fogOfWar = false);
    // The floor drawn follows the player until one is chosen. Step: 1 up, -1 down, 0 all floors and back.
    void StepFloor(int direction);
    void FollowFloor();
    void Invalidate();
    Surface Snapshot();
    fusionui::Texture AcquireTexture(std::uint32_t cell);
    fusionui::Texture AcquireExterior(Surface& captured);
}
