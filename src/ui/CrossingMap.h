#pragma once
#include "map/MapModel.h"
#include <imgui.h>

namespace fo76mm::ui {
    inline bool IsCrossing(std::string_view image) {
        return image == "drawn:B21_Atlantic" || image.starts_with("drawn:B21_Wastes");
    }

    inline void DrawCrossing(ImDrawList* draw, const WorldState::MapRef& map, ImVec2 a, ImVec2 b) {
        const bool ocean = map.image == "drawn:B21_Atlantic";
        const auto color = ocean ? IM_COL32(22, 56, 68, 255) : IM_COL32(80, 73, 53, 255);
        draw->AddRectFilled(a, b, color);
        const float dx = (b.x - a.x) / float(map.right - map.left);
        const float dy = (b.y - a.y) / float(map.bottom - map.top);
        if (dx <= 0 || dy <= 0) return;
        constexpr auto grid = IM_COL32(210, 226, 215, 29);
        for (int x = 8; x < map.right - map.left; x += 8)
            draw->AddLine({a.x + dx * x, a.y}, {a.x + dx * x, b.y}, grid);
        for (int y = 8; y < map.bottom - map.top; y += 8)
            draw->AddLine({a.x, a.y + dy * y}, {b.x, a.y + dy * y}, grid);
        if (ocean) {
            // The western mouth of the Thames meets the Atlantic at atlas Y +2480.
            const float lane = a.y - (float(map.top) + 2480.f / 4096.f) * dy;
            for (int i = 0; i < 48; ++i)
                draw->AddLine({a.x + dx * (2 * i), lane}, {a.x + dx * (2 * i + 1), lane}, IM_COL32(236, 210, 133, 220), 2.f);
        }
    }
}
