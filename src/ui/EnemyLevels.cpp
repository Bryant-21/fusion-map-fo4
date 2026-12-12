#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "map/view/LiveCamera.h"
#include "map/view/Palette.h"

#include <imgui.h>

#include <algorithm>

namespace fo76mm::ui {
    namespace {
        // False behind the live map's camera.
        bool Corner(const view::View& v, double px, double py, ImVec2& out) {
            double x = 0, y = 0;
            bool front = true;
            if (v.live) {
                double wx = 0, wy = 0;
                maptf::AffinePixelToWorld(v.live->affine, px, py, wx, wy);
                front = view::ProjectWorld(*v.live, wx, wy, v.live->ground ? v.live->ground(wx, wy) : v.live->groundZ, x, y);
            } else {
                view::MapToScreen(v, px, py, x, y);
            }
            out = {static_cast<float>(x), static_cast<float>(y)};
            return front;
        }
    }

    void DrawEnemyLevels(ImDrawList* list, const UiState& s, const MapState& model, view::Viewport vp) {
        const auto& levels = *model.enemyLevels;
        if (model.preferences->enemyLevels != "map" || model.nuke->active || levels.world != s.world->id) return;
        ImU32 colors[3];
        for (const auto danger : {enemy_level::Danger::Low, enemy_level::Danger::Even, enemy_level::Danger::High}) {
            const auto c = view::DangerColor(danger, model.preferences->colorblindPalette);
            colors[static_cast<int>(danger)] = IM_COL32(c.r, c.g, c.b, 56);
        }
        const auto white = ImGui::GetFontTexUvWhitePixel();
        for (const auto& r : levels.rects) {
            ImVec2 a, b, c, d;
            if (!Corner(s.view, r.left, r.top, a) || !Corner(s.view, r.right, r.top, b) ||
                !Corner(s.view, r.right, r.bottom, c) || !Corner(s.view, r.left, r.bottom, d)) continue;
            const auto [left, right] = std::minmax({a.x, b.x, c.x, d.x});
            const auto [top, bottom] = std::minmax({a.y, b.y, c.y, d.y});
            if (right < 0 || bottom < 0 || left > vp.width || top > vp.height) continue;
            // Not AddQuadFilled: its antialiased edges would show as seams between cells.
            list->PrimReserve(6, 4);
            list->PrimQuadUV(a, b, c, d, white, white, white, white, colors[static_cast<int>(r.danger)]);
        }
    }
}
