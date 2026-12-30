#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/CountryMap.h"

#include "fusionui/Kit.h"
#include "map/MapPackLoader.h"
#include "ui/CountryTiles.h"
#include "ui/CrossingMap.h"
#include "ui/MapClient.h"
#include "ui/Theme.h"
#include "ui/TopographyRenderer.h"

#include <algorithm>

namespace fo76mm::ui {
    namespace {
        constexpr ImU32 kInk = IM_COL32(46, 38, 28, 255), kHalo = IM_COL32(244, 236, 214, 215);

        void DrawTowns(ImDrawList* list, const WorldState& world, const AtlasView& view, ImVec2 min, ImVec2 max, float icon) {
            const float px = fusionui::kit::UiScale();
            const double scale = view.scale / px;
            constexpr float kText[]{14, 17, 22};
            constexpr double kShownFrom[]{6, 2.2, 0};  // pixels to a cell
            std::vector<view::LabelBox> occupied;
            // Cities first: where names collide, the larger town keeps its own.
            for (int size = 2; size >= 0; --size) {
                if (scale < kShownFrom[size]) continue;
                auto* font = size == 0 ? theme::Fonts().regular : theme::Fonts().bold;
                const float height = kText[size] * px;
                for (const auto& town : world.towns) {
                    if (town.size != size) continue;
                    const auto at = view.Screen(town.x, town.y);
                    if (at.x < min.x || at.y < min.y || at.x > max.x || at.y > max.y) continue;
                    const auto extent = font->CalcTextSizeA(height, FLT_MAX, 0, town.name.c_str());
                    const auto box = view::PlaceRegionLabel(at.x, at.y + std::max(0.8 * height, 0.5 * (icon + height)), extent.x + 8 * px, extent.y, {min.x, min.y, max.x, max.y}, occupied);
                    if (!box) continue;
                    occupied.push_back(*box);
                    const ImVec2 pos{static_cast<float>(box->left) + 4 * px, static_cast<float>(box->top)};
                    const float halo = std::max(1.0F, px);
                    for (const auto [x, y] : {std::pair{-1, -1}, {0, -1}, {1, -1}, {-1, 0}, {1, 0}, {-1, 1}, {0, 1}, {1, 1}})
                        list->AddText(font, height, {pos.x + x * halo, pos.y + y * halo}, kHalo, town.name.c_str());
                    list->AddText(font, height, pos, kInk, town.name.c_str());
                }
            }
        }
    }

    void DrawInstalledWorld(MapClient& client, ImDrawList* list, const WorldState::MapRef& map, ImVec2 a, ImVec2 b) {
        list->AddRectFilled(a, b, theme::PanelFill());
        if (IsCrossing(map.image)) {
            DrawCrossing(list, map, a, b);
        } else if (map.terrain.object) {
            const auto* terrain = client.RegionTerrain(map);
            if (!terrain) return;
            const auto area = topo::Project(terrain->bounds, map.terrain.bounds, b.x - a.x, b.y - a.y);
            auto style = *client.Model().config;
            style.mapMode = topo::DefaultTerrainStyle(map.terrain.world, map.terrain.plugin);
            style.topoContours = false;  // a tangle at this size, and the country has none
            list->PushClipRect(a, b, true);
            DrawTopographicImage(list, *client.MapTexture(terrain->image, false), {a.x + float(area.left), a.y + float(area.top)},
                {a.x + float(area.right), a.y + float(area.bottom)}, *terrain, style);
            list->PopClipRect();
        } else if (!map.image.empty()) {
            if (const auto* image = client.MapTexture(map.image, false))
                list->AddImage(image->Id(), a, b, {float(map.u0), float(map.v0)}, {float(map.u1), float(map.v1)});
        }
    }

    void DrawCountryMap(MapClient& client, ImDrawList* list, const WorldState& world, const AtlasView& view, ImVec2 min, ImVec2 max, float icon) {
        list->PushClipRect(min, max, true);
        const country::Rect area{view.left + (min.x - view.at.x) / view.scale, view.top + (min.y - view.at.y) / view.scale,
                                 view.left + (max.x - view.at.x) / view.scale, view.top + (max.y - view.at.y) / view.scale};
        client.VisitCountry(area, view.scale / fusionui::kit::UiScale(), [&](const fusionui::Texture& texture, const country::Rect& piece, const country::Rect& uv) {
            list->AddImage(texture.Id(), view.Screen(piece.left, piece.top), view.Screen(piece.right, piece.bottom),
                {float(uv.left), float(uv.top)}, {float(uv.right), float(uv.bottom)});
        });
        for (const auto& map : world.availableMaps)
            if (map.right > map.left && map.bottom > map.top)
                DrawInstalledWorld(client, list, map, view.Screen(map.left, map.top), view.Screen(map.right, map.bottom));
        DrawTowns(list, world, view, min, max, icon);
        list->PopClipRect();
    }
}
