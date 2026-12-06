#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#include "fusionui/fo4/HudGame.h"
#endif
#include "ui/Views.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "fusionui/modern/Widgets.h"
#include "map/MapPackLoader.h"
#include "map/MapPreferences.h"
#include "map/MarkerList.h"
#include "ui/TopographyRenderer.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <algorithm>
#include <cmath>

namespace fo76mm::ui {
    void RequestHudUpdate(UiState& state) {
        if (ImGui::GetTime() < state.nextHudUpdate) return;
        state.nextHudUpdate = ImGui::GetTime() + 1.0 / 30.0;
        Native("fullScreenMapUpdateHud");
    }

    namespace {
        namespace mini = view::minimap;

        bool Sync(MapClient& client) {
            auto& state = client.State();
            const auto& model = client.Model();
            if (!model.world || !model.player->show || !model.world->worldBounds.Valid()) return false;
            if (state.world != model.world) {
                state.world = model.world;
                state.haveCentered = false;
                state.viewDirty = false;
                state.activities.reset();
                state.minimapActors.clear();
                state.seenTrail.reset();
                state.minimapPlayer = *model.player;
                state.markerColor = model.world->markerColor;
                state.markerColorize = model.world->markerColorize;
                client.UsePackAtlas(model.world->id, model.world->scenePlugin);
            }
            if (state.activities != model.activities || state.pins != model.pins) {
                state.activities = model.activities;
                state.pins = model.pins;
                state.markers = MergeMarkers(*model.world, {}, *model.pins, model.activities.get());
                std::erase_if(state.minimapActors, [&](const auto& item) {
                    return std::ranges::none_of(model.activities->actors, [&](const auto& actor) { return actor.id == item.first; });
                });
            }
            return true;
        }

        ImU32 Color(view::Rgb color, int alpha = 255) { return IM_COL32(color.r, color.g, color.b, alpha); }

        void Trail(ImDrawList* list, UiState& state, const MapState& model, ImVec2 center,
                   const mini::Projection& projection, std::string_view shape, float scale) {
            SyncTrail(state, model);
            if (state.trailSelection.empty()) return;
            const double cacheScale = std::min(projection.unitsX, projection.unitsY) * projection.radius / projection.range;
            const view::Viewport viewport{4 * projection.range * cacheScale / projection.unitsX,
                                          4 * projection.range * cacheScale / projection.unitsY};
            const auto& cached = state.trailView;
            const double cx = (state.trailViewport.width / 2 - cached.tx) / cached.s;
            const double cy = (state.trailViewport.height / 2 - cached.ty) / cached.s;
            // A padded, unrotated cache avoids scanning the entire history as the player turns or takes a step.
            if (state.seenTrail != model.trail || state.trailRenderedFrom < 0 || cached.s != cacheScale ||
                state.trailViewport.width != viewport.width || state.trailViewport.height != viewport.height ||
                std::hypot((projection.px - cx) * projection.unitsX, (projection.py - cy) * projection.unitsY) > projection.range / 4) {
                state.trailView = {cacheScale, viewport.width / 2 - projection.px * cacheScale,
                    viewport.height / 2 - projection.py * cacheScale};
                state.trailViewport = viewport;
                state.trailLines = view::TrailLines(state.trailSelection, state.trailView, viewport);
                state.seenTrail = model.trail;
                state.trailRenderedFrom = 0;
            }
            const double radius = projection.radius - 2 * scale - 1;
            if (radius <= 0) return;
            const auto boundary = mini::Boundary(radius, shape);
            const auto right = projection.Screen(projection.px + 1, projection.py);
            const auto down = projection.Screen(projection.px, projection.py + 1);
            const auto screen = [&](double x, double y) {
                const double dx = (x - state.trailView.tx) / state.trailView.s - projection.px;
                const double dy = (y - state.trailView.ty) / state.trailView.s - projection.py;
                return mini::Point{dx * right.x + dy * down.x, dx * right.y + dy * down.y};
            };
            const auto color = Color(view::QuestPaletteFor(model.preferences->colorblindPalette).bright, 204);
            for (const auto& line : state.trailLines) {
                auto a = screen(line.ax, line.ay), b = screen(line.bx, line.by);
                if (std::min(a.x, b.x) > radius || std::max(a.x, b.x) < -radius ||
                    std::min(a.y, b.y) > radius || std::max(a.y, b.y) < -radius) continue;
                if (!(mini::Contains(a, radius, shape) && mini::Contains(b, radius, shape)) && !mini::ClipLine(a, b, boundary)) continue;
                const ImVec2 from{center.x + static_cast<float>(a.x), center.y + static_cast<float>(a.y)};
                const ImVec2 to{center.x + static_cast<float>(b.x), center.y + static_cast<float>(b.y)};
                list->AddLine(from, to, IM_COL32(12, 16, 18, 210), 4 * scale);
                list->AddLine(from, to, color, 2 * scale);
            }
        }

        void Marker(MapClient& client, ImDrawList* list, const view::Marker& marker, ImVec2 at, float size,
                    const view::VisibilityContext& visibility, const view::PaletteContext& context) {
            const auto palette = view::MarkerPalette(marker, visibility, context);
            const auto color = Color(palette.bright);
            if (marker.kind == view::MarkerKind::Actor) {
                DrawActorIcon(list, marker, visibility.actors, at, size * 0.6F, palette);
                return;
            }
            if (DrawBuiltinIcon(list, marker.sym, at, size, 1, context.colorblindPalette, marker.tracked, marker.mainQuest)) return;
            if (!client.DrawMarkerIcon(list, marker.sym, at, size,
                {Color(palette.shadow), Color(palette.dim), Color(palette.mid), color})) list->AddCircle(at, size * 0.25F, color);
        }

        void Image(MapClient& client, ImDrawList* list, ImVec2 center, mini::Projection projection,
                   const std::vector<mini::Point>& boundary, ImU32 tint, std::string_view style) {
            const auto& world = *client.Model().world;
            const bool outdoors = !world.image.starts_with("interior:");
            const fusionui::Texture* texture = nullptr;
            double width = world.mapW, height = world.mapH;
            const auto reframe = [&](const topo::Bounds& drawn) {
                width = texture->width;
                height = texture->height;
                projection = projection.Reframe((drawn.left - world.worldBounds.left) / projection.unitsX,
                    (world.worldBounds.top - drawn.top) / projection.unitsY,
                    (drawn.right - drawn.left) / (projection.unitsX * width), (drawn.top - drawn.bottom) / (projection.unitsY * height));
                tint = IM_COL32_WHITE;
            };
            // Fills the boundary clipped to [0, w] x [0, h] of the projection with a texture whose (0, 0) is (u0, v0)
            // pixels into its pixelsX x pixelsY image.
            const auto fill = [&](const fusionui::Texture& image, const mini::Projection& p, double w, double h, ImU32 color,
                                  double u0, double v0, double pixelsX, double pixelsY) {
                const auto clipped = mini::ClipToMap(boundary, p, w, h);
                if (clipped.size() < 3) return false;
                std::vector<ImVec2> points;
                for (const auto q : clipped) points.push_back({center.x + static_cast<float>(q.x), center.y + static_cast<float>(q.y)});
                const int first = list->VtxBuffer.Size;
                list->PushTextureID(image.Id());
                list->AddConvexPolyFilled(points.data(), static_cast<int>(points.size()), color);
                for (int i = first; i < list->VtxBuffer.Size; ++i) {
                    auto& vertex = list->VtxBuffer[i];
                    const auto map = p.Map(vertex.pos.x - center.x, vertex.pos.y - center.y);
                    vertex.uv = {static_cast<float>(std::clamp((u0 + map.x) / pixelsX, 0.0, 1.0)),
                        static_cast<float>(std::clamp((v0 + map.y) / pixelsY, 0.0, 1.0))};
                }
                list->PopTextureID();
                return true;
            };
            // The live capture draws only the loaded cells; the map's own image shows around them.
            const auto liveOver = [&, base = projection] {
                interior::Surface captured;
                const auto* live = style == "live" && outdoors ? client.ExteriorTexture(captured) : nullptr;
                if (!live) return;
                const double left = std::max(captured.loadedLeft, captured.left);
                const double right = std::min(captured.loadedRight, captured.left + captured.width);
                const double top = std::min(captured.loadedTop, captured.top);
                const double bottom = std::max(captured.loadedBottom, captured.top - captured.height);
                if (right <= left || top <= bottom) return;
                const double unitsPerPixelX = captured.width / captured.pixelsX, unitsPerPixelY = captured.height / captured.pixelsY;
                const auto p = base.Reframe((left - world.worldBounds.left) / base.unitsX, (world.worldBounds.top - top) / base.unitsY,
                    unitsPerPixelX / base.unitsX, unitsPerPixelY / base.unitsY);
                fill(*live, p, (right - left) / unitsPerPixelX, (top - bottom) / unitsPerPixelY,
                    captured.realistic ? IM_COL32_WHITE : fusionui::common::HudColor(),
                    (left - captured.left) / unitsPerPixelX, (captured.top - top) / unitsPerPixelY, captured.pixelsX, captured.pixelsY);
            };
            if (outdoors && style == "realistic") {
                topo::Bounds drawn;
                if ((texture = client.RealisticTexture(drawn))) reframe(drawn);
            }
            // A relief minimap style, or a world with no map image: its topography (that world in the map's style
            // when it is one, else Relief Atlas).
            const bool reliefStyle = outdoors && topo::StyleIndex(style) >= 0;
            const topo::Terrain* terrain = nullptr;
            if (!texture && (reliefStyle || world.image.starts_with(MapPackLoader::kDrawnPrefix)) && (terrain = client.Topography()) &&
                (texture = client.MapTexture(terrain->image, false)))
                reframe(terrain->bounds);
            else terrain = nullptr;
            if (!texture && !world.image.starts_with(MapPackLoader::kDrawnPrefix)) texture = client.MapTexture(world.image);
            if (!texture) { liveOver(); return; }
            bool shaded = false;
            if (terrain && mini::ClipToMap(boundary, projection, width, height).size() >= 3) {
                auto shading = *client.Model().config;
                if (reliefStyle) shading.mapMode = style;
                else if (topo::StyleIndex(shading.mapMode) < 0) shading.mapMode = topo::Styles[0].id;
                shaded = PushTopographicShader(list, *texture, *terrain, shading);
            }
            fill(*texture, projection, width, height, tint, 0, 0, width, height);
            if (shaded) list->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
            liveOver();
        }
    }

    void DrawMinimapPlacement(MapClient& client, const fusionui::FrameContext& frame, bool settings) {
        auto& state = client.State();
        const auto& preferences = *client.Model().preferences;
        const mini::Placement layout{frame.width, frame.height, preferences.minimapSize};
        const float scale = static_cast<float>(layout.scale), size = static_cast<float>(layout.size), radius = size / 2;
        const auto accent = fo76mm::ui::theme::Ink();
        auto center = layout.Center(state.minimapPosition);
        const auto pressed = [](ImGuiKey key) { return ImGui::IsKeyPressed(key); };
        center.x += 4 * scale * (int(pressed(ImGuiKey_RightArrow) || pressed(ImGuiKey_GamepadDpadRight)) -
                                int(pressed(ImGuiKey_LeftArrow) || pressed(ImGuiKey_GamepadDpadLeft)));
        center.y += 4 * scale * (int(pressed(ImGuiKey_DownArrow) || pressed(ImGuiKey_GamepadDpadDown)) -
                                int(pressed(ImGuiKey_UpArrow) || pressed(ImGuiKey_GamepadDpadUp)));
        if (std::abs(frame.leftStickX) > 0.2F) center.x += frame.leftStickX * 400 * scale * frame.deltaSeconds;
        if (std::abs(frame.leftStickY) > 0.2F) center.y -= frame.leftStickY * 400 * scale * frame.deltaSeconds;
        state.minimapPosition = layout.Position(center);
        center = layout.Center(state.minimapPosition);

        constexpr auto flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav;
        ImGui::SetNextWindowPos({static_cast<float>(center.x) - radius, static_cast<float>(center.y) - radius});
        ImGui::SetNextWindowSize({size, size});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::Begin("##minimapPlacement", nullptr, flags | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground);
        ImGui::InvisibleButton("##minimapDrag", {size, size});
        const auto mouse = ImGui::GetIO().MousePos;
        if (ImGui::IsItemActivated()) state.minimapGrab = {mouse.x - center.x, mouse.y - center.y};
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            state.minimapPosition = layout.Position({mouse.x - state.minimapGrab.x, mouse.y - state.minimapGrab.y});
            center = layout.Center(state.minimapPosition);
        }
        if (ImGui::IsItemHovered() || ImGui::IsItemActive()) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        const ImVec2 at{static_cast<float>(center.x), static_cast<float>(center.y)};
        std::vector<ImVec2> outline;
        for (const auto p : mini::Boundary(radius - 3 * scale, preferences.minimapShape))
            outline.push_back({at.x + static_cast<float>(p.x), at.y + static_cast<float>(p.y)});
        auto* list = ImGui::GetWindowDrawList();
        list->PushClipRectFullScreen();
        list->AddConvexPolyFilled(outline.data(), static_cast<int>(outline.size()), IM_COL32(12, 17, 15, 235));
        list->AddPolyline(outline.data(), static_cast<int>(outline.size()), mini::BorderColor(preferences.minimapBorder, accent), ImDrawFlags_Closed, 2 * scale);
        DrawPlayerIcon(list, at, 0, MakePaletteContext(state, client.Model()).pip, scale);
        const auto labelText = i18n::Text("MINIMAP");
        const auto* label = labelText.c_str();
        auto* font = settings ? fusionui::modern::theme::CurrentFonts().bold : fo76mm::ui::theme::Fonts().bold;
        const auto text = font->CalcTextSizeA(18 * scale, FLT_MAX, 0, label);
        list->AddText(font, 18 * scale, {at.x - text.x / 2, at.y - 42 * scale}, accent, label);
        list->PopClipRect();
        ImGui::End();
        ImGui::PopStyleVar(2);

        ImGui::SetNextWindowPos({frame.width / 2, frame.height - 24 * scale}, ImGuiCond_Always, {0.5F, 1});
        ImGui::Begin("##minimapPlacementControls", nullptr, flags | ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::PushFont(settings ? fusionui::modern::theme::CurrentFonts().body : fo76mm::ui::theme::Fonts().regular,
            settings ? fusionui::modern::theme::Px(16) : 18 * scale);
        ImGui::TextUnformatted(i18n::Text("Drag the preview to move the minimap. Arrows / D-pad / left stick also move it.").c_str());
        ImGui::TextUnformatted(i18n::Text("Enter / A: Save    Esc / B: Cancel").c_str());
        ImGui::SetKeyOwner(ImGuiKey_Escape, ImGuiKeyOwner_Any);
        ImGui::SetKeyOwner(ImGuiKey_GamepadFaceRight, ImGuiKeyOwner_Any);
        const auto saveLabel = i18n::Text("Save position");
        const auto cancelLabel = i18n::Text("Cancel");
        const bool save = (settings ? fusionui::modern::w::Primary(saveLabel.c_str()) :
                          fusionui::kit::Button(saveLabel.c_str(), {140 * scale, 36 * scale})) ||
                          ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceDown, false);
        ImGui::SameLine();
        const bool cancel = (settings ? fusionui::modern::w::Button(cancelLabel.c_str()) :
                            fusionui::kit::Button(cancelLabel.c_str(), {100 * scale, 36 * scale})) ||
                            ImGui::IsKeyPressed(ImGuiKey_Escape, false) || ImGui::IsKeyPressed(ImGuiKey_GamepadFaceRight, false);
        ImGui::PopFont();
        ImGui::End();
        if (save || cancel) {
            if (save && !cancel) {
                auto updated = preferences;
                updated.minimapX = state.minimapPosition.x;
                updated.minimapY = state.minimapPosition.y;
                SavePreferences(state, updated);
            }
            state.movingMinimap = false;
            state.focusOptions = true;
        }
    }

    namespace {
        struct LocalMap {
            ImVec2 center;
            float radius, scale;
            double range;
            std::string_view shape, border;
            ImU32 accent;
            std::string_view style;  // the saved choice; "auto" follows the full-screen Map Style
        };

        // The player-centred, heading-up map shared by the HUD minimap and the Pip-Boy glance.
        void DrawLocalMap(MapClient& client, const fusionui::FrameContext& frame, const LocalMap& layout) {
            auto& state = client.State();
            if (!Sync(client)) return;
            const auto& model = client.Model();
            const auto& world = *model.world;
            const auto preferences = MapModel::Get().Snapshot().preferences;
            const auto [center, radius, scale, range, shape, border, accent, choice] = layout;
            const double unitsX = (world.worldBounds.right - world.worldBounds.left) / world.mapW;
            const double unitsY = (world.worldBounds.top - world.worldBounds.bottom) / world.mapH;
            const float ease = 1 - std::exp(-30 * frame.deltaSeconds);
            const auto& player = *model.player;
            auto& smooth = state.minimapPlayer;
            if (std::hypot((player.px - smooth.px) * unitsX, (player.py - smooth.py) * unitsY) > range * 2) smooth = player;
            smooth.px = std::lerp(smooth.px, player.px, ease);
            smooth.py = std::lerp(smooth.py, player.py, ease);
            smooth.deg += std::remainder(player.deg - smooth.deg, 360.0) * ease;
            const mini::Projection projection{smooth.px, smooth.py, smooth.deg, unitsX, unitsY, radius - 3 * scale, range};
            const auto boundary = mini::Boundary(projection.radius, shape);
            std::vector<ImVec2> outline;
            for (const auto p : boundary) outline.push_back({center.x + static_cast<float>(p.x), center.y + static_cast<float>(p.y)});
            auto* list = ImGui::GetBackgroundDrawList();
            list->AddConvexPolyFilled(outline.data(), static_cast<int>(outline.size()), IM_COL32(12, 17, 15, 235));
            Image(client, list, center, projection, boundary, world.image.starts_with("interior:") && !preferences->minimapRealistic ? accent : IM_COL32_WHITE,
                LocalMapStyle(choice, model.config->mapMode));
            if (preferences->showTrail && model.trail->world == world.id)
                Trail(list, state, model, center, projection, shape, scale);
            const auto visibility = MakeVisibility(state, model);
            const auto palette = MakePaletteContext(state, model);
            const auto edge = mini::Boundary(projection.radius - 14 * scale, shape);
            // Out of range, a tracked objective rides the frame toward it, turning and sliding as the player moves.
            const auto arrow = [&](mini::Point point, ImU32 fill, bool waypoint, const std::string& name = {}) {
                mini::Point from{0, 0};
                if (!mini::ClipLine(from, point, edge)) return;
                const ImVec2 at{center.x + static_cast<float>(point.x), center.y + static_cast<float>(point.y)};
                const auto angle = static_cast<float>(std::atan2(point.y, point.x));
                if (waypoint) DrawEdgeWaypoint(list, at, angle, fill, 0.8F * scale);
                else DrawEdgeArrow(list, at, angle, fill, 0.8F * scale);
                const auto inner = static_cast<float>(projection.radius);
                if (preferences->arrowQuestNames && !name.empty())
                    DrawEdgeArrowLabel(list, at, name, fill, 0.8F * scale, {center.x - inner, center.y - inner}, {center.x + inner, center.y + inner});
            };
            for (const auto& marker : state.markers) {
                if (!view::IsShown(marker, visibility)) continue;
                if (marker.kind == view::MarkerKind::Quest && marker.tracked) {
                    const auto point = projection.Screen(marker.px, marker.py);
                    if (!mini::Contains(point, projection.radius, shape, 12 * scale)) {
                        arrow(point, ObjectiveArrowInk(model.preferences->colorblindPalette), false, marker.name);
                        continue;
                    }
                }
                auto point = mini::Point{marker.px, marker.py};
                if (marker.kind == view::MarkerKind::Actor) {
                    auto [it, inserted] = state.minimapActors.try_emplace(marker.id, point);
                    it->second.x = std::lerp(it->second.x, point.x, ease);
                    it->second.y = std::lerp(it->second.y, point.y, ease);
                    point = it->second;
                }
                point = projection.Screen(point.x, point.y);
                if (!mini::Contains(point, projection.radius, shape, 12 * scale)) continue;
                Marker(client, list, marker, {center.x + static_cast<float>(point.x), center.y + static_cast<float>(point.y)}, 22 * scale, visibility, palette);
            }
            if (model.waypoint->show) {
                const auto point = projection.Screen(model.waypoint->px, model.waypoint->py);
                if (mini::Contains(point, projection.radius, shape, 10 * scale))
                    DrawBuiltinIcon(list, "b21_Pin_note", {center.x + static_cast<float>(point.x), center.y + static_cast<float>(point.y)}, 20 * scale);
                else arrow(point, Color(palette.pip.bright), true);
            }
            list->AddPolyline(outline.data(), static_cast<int>(outline.size()), mini::BorderColor(border, accent), ImDrawFlags_Closed, 2 * scale);
            DrawPlayerIcon(list, center, 0, palette.pip, scale);
            const double northAngle = -smooth.deg * std::numbers::pi / 180.0;
            const ImVec2 north{center.x + static_cast<float>(std::sin(northAngle)) * (radius - 14 * scale),
                center.y - static_cast<float>(std::cos(northAngle)) * (radius - 14 * scale)};
            list->AddText(fo76mm::ui::theme::Fonts().bold, 14 * scale, {north.x - 5 * scale, north.y - 7 * scale}, accent, "N");
        }
    }

    void DrawMinimap(MapClient& client, const fusionui::FrameContext& frame) {
        const auto preferences = MapModel::Get().Snapshot().preferences;
        if (!preferences->minimap) return;
        RequestHudUpdate(client.State());
#ifndef FUSIONMAP_PREVIEW
        if (!fusionui::fo4::hud::Visible() || fusionui::IsOpen(MapClient::Get()) || fusionui::IsOpen(MapClient::Settings())) return;
#endif
        const mini::Placement layout{frame.width, frame.height, preferences->minimapSize};
        const auto placed = layout.Center({preferences->minimapX, preferences->minimapY});
        DrawLocalMap(client, frame, {{static_cast<float>(placed.x), static_cast<float>(placed.y)}, static_cast<float>(layout.size / 2),
            static_cast<float>(layout.scale), preferences->minimapRange, preferences->minimapShape, preferences->minimapBorder,
            fo76mm::ui::theme::Ink(), preferences->minimapStyle});
    }

    void DrawGlance(MapClient& client, const fusionui::FrameContext& frame) {
        // The layout height that keeps it legible at the screen's real size.
        constexpr float kGlanceLayoutHeight = 300;
        RequestHudUpdate(client.State());
        // White: the Pip-Boy's screen effect tints everything with the player's Pip-Boy colour.
        const auto preferences = MapModel::Get().Snapshot().preferences;
        DrawLocalMap(client, frame, {{frame.width / 2, frame.height / 2}, std::min(frame.width, frame.height) / 2,
            frame.height / kGlanceLayoutHeight, preferences->glanceRange, "square", "off", IM_COL32_WHITE, preferences->glanceStyle});
    }
}
