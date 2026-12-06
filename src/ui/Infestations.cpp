#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"
#include "ui/MapClient.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace fo76mm::ui {
    void DrawInfestations(MapClient& client, ImDrawList* list, const UiState& state, const MapState& model) {
        const auto& data = *model.infestations;
        if (!state.world || data.world.empty() ||
            !std::ranges::equal(data.world, state.world->worldspace, [](unsigned char a, unsigned char b) {
                return std::tolower(a) == std::tolower(b);
            })) return;
        const auto screen = [&](double x, double y) {
            double sx = 0, sy = 0;
            view::MapToScreen(state.view, x, y, sx, sy);
            return ImVec2{static_cast<float>(sx), static_cast<float>(sy)};
        };
        for (const auto& fog : data.fogs) {
            const auto center = screen(fog.px, fog.py);
            for (std::size_t i = 0; i < data.layers.size(); ++i) {
                const auto& layer = data.layers[i];
                const auto* texture = client.MapTexture(layer.src, false);
                if (!texture) continue;
                const float half = static_cast<float>(fog.radius * layer.scale * state.view.s);
                const double angle = std::fmod(ImGui::GetTime(), layer.period) / layer.period *
                    2 * std::numbers::pi * (i % 2 ? -1 : 1);
                const float cosine = static_cast<float>(std::cos(angle)), sine = static_cast<float>(std::sin(angle));
                const auto corner = [&](float x, float y) {
                    return ImVec2{center.x + half * (x * cosine - y * sine),
                                  center.y + half * (x * sine + y * cosine)};
                };
                list->AddImageQuad(texture->Id(), corner(-1, -1), corner(1, -1), corner(1, 1), corner(-1, 1),
                    {0, 0}, {1, 0}, {1, 1}, {0, 1}, IM_COL32(255, 255, 255, fog.discovered ? 153 : 242));
            }
            if (fog.site) {
                const auto site = screen(fog.site->first, fog.site->second);
                const float radius = static_cast<float>(9 * state.view.s);
                list->AddCircleFilled(site, radius, IM_COL32(20, 18, 16, 217));
                list->AddCircle(site, radius, IM_COL32(20, 18, 16, 230), 0, static_cast<float>(5 * state.view.s));
                list->AddCircle(site, radius, IM_COL32(215, 208, 192, 255), 0, static_cast<float>(3 * state.view.s));
                const auto mouse = ImGui::GetMousePos();
                if (!fog.name.empty() && std::hypot(mouse.x - site.x, mouse.y - site.y) <= radius)
                    ImGui::SetTooltip("%s", fog.name.c_str());
            }
        }
    }
}
