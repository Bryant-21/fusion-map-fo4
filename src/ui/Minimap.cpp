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
#include "ui/CountryMap.h"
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
                state.minimapActors.clear();
                state.seenTrail.reset();
                state.minimapPlayer = *model.player;
                state.markerColor = model.world->markerColor;
                state.markerColorize = model.world->markerColorize;
                state.markerColorSet = model.world->markerColorSet;
                client.UsePackAtlas(model.world->id, model.world->scenePlugin);
            }
            if (state.localMarkers.Sync(model)) {
                std::erase_if(state.minimapActors, [&](const auto& item) {
                    return std::ranges::none_of(*model.actors, [&](const auto& actor) { return actor.id == item.first; });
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
                state.trailLines = view::TrailLines(state.trailSelection, 0, static_cast<double>(state.trailSelection.size() - 1),
                                                    state.trailView, viewport, scale);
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
            std::vector<view::TrailStrip> shown;
            for (const auto& line : state.trailLines) {
                auto a = screen(line[0].x, line[0].y);
                bool inside = mini::Contains(a, radius, shape), joined = false;
                for (std::size_t i = 1; i < line.size(); ++i) {
                    const auto b = screen(line[i].x, line[i].y);
                    const bool next = mini::Contains(b, radius, shape);
                    auto from = a, to = b;
                    if ((inside && next) || mini::ClipLine(from, to, boundary)) {
                        if (!joined) shown.push_back({{center.x + from.x, center.y + from.y}});
                        shown.back().push_back({center.x + to.x, center.y + to.y});
                        joined = next;
                    } else joined = false;
                    a = b;
                    inside = next;
                }
            }
            DrawTrailLine(list, shown, view::QuestPaletteFor(model.preferences->colorblindPalette).bright, scale);
        }

        // `angle` turns the arrow clockwise from up, in radians.
        void ActorShape(ImDrawList* list, std::string_view shape, ImVec2 at, float r, float angle, ImU32 fill, ImU32 rim) {
            if (shape == "dot") {
                list->AddCircleFilled(at, r, fill);
                list->AddCircle(at, r, rim, 0, r / 3);
                return;
            }
            const float c = std::cos(angle), s = std::sin(angle);
            const auto turned = [&](float x, float y) { return ImVec2{at.x + (x * c - y * s) * r, at.y + (x * s + y * c) * r}; };
            std::vector<ImVec2> points;
            if (shape == "arrow") points = {turned(0, -1.3F), turned(1, 1), turned(0, 0.45F), turned(-1, 1)};
            else if (shape == "diamond") points = {{at.x, at.y - 1.25F * r}, {at.x + r, at.y}, {at.x, at.y + 1.25F * r}, {at.x - r, at.y}};
            else points = {{at.x - 0.85F * r, at.y - 0.85F * r}, {at.x + 0.85F * r, at.y - 0.85F * r},
                           {at.x + 0.85F * r, at.y + 0.85F * r}, {at.x - 0.85F * r, at.y + 0.85F * r}};
            list->AddConcavePolyFilled(points.data(), static_cast<int>(points.size()), fill);
            list->AddPolyline(points.data(), static_cast<int>(points.size()), rim, ImDrawFlags_Closed, r / 3);
        }

        // The HUD minimap's own NPC shapes; the Pip-Boy glance passes none.
        struct IconChoices {
            const PreferencesState& preferences;
            double heading;  // the minimap's, in degrees
        };

        void Marker(MapClient& client, ImDrawList* list, const view::Marker& marker, ImVec2 at, float size,
                    const view::VisibilityContext& visibility, const view::PaletteContext& context, const IconChoices* choices) {
            const auto palette = view::MarkerPalette(marker, visibility, context);
            const auto alpha = view::FloorAlpha(marker, visibility);
            if (marker.kind == view::MarkerKind::Actor) {
                if (DrawTeamPortrait(client, list, marker, at, size * 0.9F, alpha)) return;
                std::string_view shape = "icon";
                if (choices && !marker.dead) {
                    const auto& p = choices->preferences;
                    shape = marker.companion ? p.minimapCompanionShape : marker.hostile ? p.minimapEnemyShape : p.minimapFriendlyShape;
                }
                if (shape == "icon") DrawActorIcon(list, marker, visibility.actors, at, size * 0.6F, palette, alpha);
                else ActorShape(list, shape, at, size * 0.24F, static_cast<float>((marker.deg - choices->heading) * std::numbers::pi / 180.0),
                    Color(palette.bright, static_cast<int>(alpha * 255)), IM_COL32(0x18, 0x1C, 0x1D, static_cast<int>(alpha * 255)));
                return;
            }
            if (DrawBuiltinIcon(list, marker.sym, at, size, alpha, context.colorblindPalette, marker.tracked, marker.mainQuest)) return;
            const auto color = Color(palette.bright, static_cast<int>(alpha * 255));
            if (!client.DrawMarkerIcon(list, marker.sym, at, size,
                {Color(palette.shadow), Color(palette.dim), Color(palette.mid), Color(palette.bright)}, alpha)) list->AddCircle(at, size * 0.25F, color);
        }

        // Returns the share of the minimap an outdoor image covers.
        float Image(MapClient& client, ImDrawList* list, ImVec2 center, mini::Projection projection,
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
                for (auto* x : {&captured.left, &captured.loadedLeft, &captured.loadedRight}) *x += world.localX;
                for (auto* y : {&captured.top, &captured.loadedTop, &captured.loadedBottom}) *y += world.localY;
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
            if (IsCountry(world.image)) {
                const double left = world.worldBounds.left / country::kCell, top = -world.worldBounds.top / country::kCell;
                const auto part = [&](const fusionui::Texture& image, const country::Rect& piece, const country::Rect& uv) {
                    const double w = (uv.right - uv.left) * image.width, h = (uv.bottom - uv.top) * image.height;
                    constexpr double pixels = country::kPixelsPerCell;
                    fill(image, projection.Reframe((piece.left - left) * pixels, (piece.top - top) * pixels, (piece.right - piece.left) * pixels / w,
                                                   (piece.bottom - piece.top) * pixels / h),
                         w, h, IM_COL32_WHITE, uv.left * image.width, uv.top * image.height, image.width, image.height);
                };
                const double x = left + projection.px / country::kPixelsPerCell, y = top + projection.py / country::kPixelsPerCell;
                const double reach = projection.range / country::kCell * std::numbers::sqrt2;
                const auto flags = std::exchange(list->Flags, list->Flags & ~ImDrawListFlags_AntiAliasedFill);  // soft edges show between tiles
                client.VisitCountry({x - reach, y - reach, x + reach, y + reach},
                                    projection.radius / projection.range * country::kCell / fusionui::kit::UiScale(), part);
                for (const auto& map : world.availableMaps)
                    if (map.right > map.left && map.left < x + reach && map.right > x - reach && map.top < y + reach && map.bottom > y - reach &&
                        !map.image.starts_with(MapPackLoader::kDrawnPrefix))
                        if (const auto* image = client.MapTexture(map.image, false))
                            part(*image, {map.left, map.top, map.right, map.bottom}, {map.u0, map.v0, map.u1, map.v1});
                list->Flags = flags;
                liveOver();
                return 1;
            }
            if (outdoors && style == "realistic") {
                topo::Bounds drawn;
                if ((texture = client.RealisticTexture(drawn))) reframe(drawn);
            }
            // Prefer explicit terrain styles over the world's default relief.
            const bool reliefStyle = outdoors && topo::StyleIndex(style) >= 0;
            const topo::Terrain* terrain = nullptr;
            if (!texture && (reliefStyle || world.image.starts_with(MapPackLoader::kDrawnPrefix)) && (terrain = client.Topography()) &&
                (texture = client.MapTexture(terrain->image, false)))
                reframe(terrain->bounds);
            else terrain = nullptr;
            if (!texture && !world.image.starts_with(MapPackLoader::kDrawnPrefix)) texture = client.MapTexture(world.image);
            if (!texture) { liveOver(); return 0; }
            bool shaded = false;
            if (terrain && mini::ClipToMap(boundary, projection, width, height).size() >= 3) {
                auto shading = *client.Model().config;
                if (reliefStyle) shading.mapMode = style;
                else if (topo::StyleIndex(shading.mapMode) < 0)
                    shading.mapMode = topo::DefaultTerrainStyle(world.worldspace, world.terrainPlugin);
                shaded = PushTopographicShader(list, *texture, *terrain, shading);
            }
            fill(*texture, projection, width, height, tint, 0, 0, width, height);
            if (shaded) list->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
            liveOver();
            return outdoors ? static_cast<float>(mini::Area(mini::ClipToMap(boundary, projection, width, height)) / mini::Area(boundary)) : 0;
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
            bool northUp = false;
            float opacity = 1, icons = 1;
            bool hud = false;  // the HUD minimap, which takes the Minimap Icons settings
        };

        // The player-centred map shared by the HUD minimap and the Pip-Boy glance.
        void DrawLocalMap(MapClient& client, const fusionui::FrameContext& frame, const LocalMap& layout) {
            auto& state = client.State();
            if (!Sync(client)) return;
            const auto& model = client.Model();
            const auto& world = *model.world;
            const auto preferences = MapModel::Get().Snapshot().preferences;
            const auto [center, radius, scale, range, shape, border, accent, choice, northUp, opacity, icons, hud] = layout;
            const double unitsX = (world.worldBounds.right - world.worldBounds.left) / world.mapW;
            const double unitsY = (world.worldBounds.top - world.worldBounds.bottom) / world.mapH;
            const float ease = 1 - std::exp(-30 * frame.deltaSeconds);
            const auto& player = *model.player;
            auto& smooth = state.minimapPlayer;
            if (std::hypot((player.px - smooth.px) * unitsX, (player.py - smooth.py) * unitsY) > range * 2) smooth = player;
            smooth.px = std::lerp(smooth.px, player.px, ease);
            smooth.py = std::lerp(smooth.py, player.py, ease);
            smooth.deg += std::remainder(player.deg - smooth.deg, 360.0) * ease;
            smooth.view += std::remainder(player.view - smooth.view, 360.0) * ease;
            // Turned with the camera, as the compass is: a third-person body may face elsewhere.
            const double heading = northUp ? 0 : smooth.view;
            const float icon = scale * icons;
            const mini::Projection projection{smooth.px, smooth.py, heading, unitsX, unitsY, radius - 3 * scale, range};
            const auto boundary = mini::Boundary(projection.radius, shape);
            std::vector<ImVec2> outline;
            for (const auto p : boundary) outline.push_back({center.x + static_cast<float>(p.x), center.y + static_cast<float>(p.y)});
            auto* list = ImGui::GetBackgroundDrawList();
            const int firstVertex = list->VtxBuffer.Size;
            list->AddConvexPolyFilled(outline.data(), static_cast<int>(outline.size()), IM_COL32(12, 17, 15, 235));
            const int backingEnd = list->VtxBuffer.Size;
            const float covered = Image(client, list, center, projection, boundary, world.image.starts_with("interior:") && !preferences->minimapRealistic ? accent : IM_COL32_WHITE,
                LocalMapStyle(choice, model.config->mapMode));
            if (preferences->showTrail && model.trail->world == world.id)
                Trail(list, state, model, center, projection, shape, scale);
            const auto visibility = MakeVisibility(state, model);
            const auto palette = MakePaletteContext(state, model);
            const IconChoices choices{*preferences, heading};
            const auto* chosen = hud ? &choices : nullptr;
            const std::string_view questEdge = hud ? std::string_view(preferences->minimapQuestEdge) : "inside";
            const auto edge = mini::Boundary(projection.radius + (questEdge == "on" ? 0 : questEdge == "outside" ? 12 : -14) * icon, shape);
            // Out of range, a tracked objective rides the frame toward it, turning and sliding as the player moves.
            const auto arrow = [&](mini::Point point, ImU32 fill, bool waypoint, const std::string& name = {}) {
                mini::Point from{0, 0};
                if (!mini::ClipLine(from, point, edge)) return;
                const ImVec2 at{center.x + static_cast<float>(point.x), center.y + static_cast<float>(point.y)};
                const auto angle = static_cast<float>(std::atan2(point.y, point.x));
                if (waypoint) DrawEdgeWaypoint(list, at, angle, fill, 0.8F * icon);
                else DrawEdgeArrow(list, at, angle, fill, 0.8F * icon);
                const auto inner = static_cast<float>(projection.radius);
                if (preferences->arrowQuestNames && !name.empty())
                    DrawEdgeArrowLabel(list, at, name, fill, 0.8F * std::max(scale, icon), {center.x - inner, center.y - inner}, {center.x + inner, center.y + inner});
            };
            const auto draw = [&](const view::Marker& marker) {
                if (!view::IsShown(marker, visibility)) return;
                if (marker.kind == view::MarkerKind::Quest) {
                    if (!marker.tracked) return;
                    const auto point = projection.Screen(marker.px, marker.py);
                    if (!mini::Contains(point, projection.radius, shape, 12 * icon)) {
                        arrow(point, ObjectiveArrowInk(model.preferences->colorblindPalette), false, marker.name);
                        return;
                    }
                }
                auto point = mini::Point{marker.px, marker.py};
                // Companions stay: they follow the player and seldom fight alone.
                if (hud && marker.kind == view::MarkerKind::Actor && !marker.companion && !marker.dead &&
                    ((preferences->minimapSightOnly && !marker.seen) || (preferences->minimapEnemiesInCombat && marker.hostile && !player.combat)))
                    return;
                if (marker.kind == view::MarkerKind::Actor) {
                    auto [it, inserted] = state.minimapActors.try_emplace(marker.id, point);
                    it->second.x = std::lerp(it->second.x, point.x, ease);
                    it->second.y = std::lerp(it->second.y, point.y, ease);
                    point = it->second;
                }
                point = projection.Screen(point.x, point.y);
                if (!mini::Contains(point, projection.radius, shape, 12 * icon)) return;
                Marker(client, list, marker, {center.x + static_cast<float>(point.x), center.y + static_cast<float>(point.y)}, 22 * icon, visibility, palette, chosen);
            };
            for (const auto* markers : {&state.localMarkers.places, &state.localMarkers.actors, &state.localMarkers.pins})
                std::ranges::for_each(*markers, draw);
            if (model.waypoint->show) {
                const auto point = projection.Screen(model.waypoint->px, model.waypoint->py);
                if (mini::Contains(point, projection.radius, shape, 10 * icon))
                    DrawBuiltinIcon(list, "b21_Pin_note", {center.x + static_cast<float>(point.x), center.y + static_cast<float>(point.y)}, 20 * icon);
                else arrow(point, Color(palette.pip.bright), true);
            }
            list->AddPolyline(outline.data(), static_cast<int>(outline.size()), mini::BorderColor(border, accent), ImDrawFlags_Closed, 2 * scale);
            DrawPlayerIcon(list, center, northUp ? smooth.deg : 0, palette.pip, icon);
            const double northAngle = -heading * std::numbers::pi / 180.0;
            const ImVec2 north{center.x + static_cast<float>(std::sin(northAngle)) * (radius - 14 * scale),
                center.y - static_cast<float>(std::cos(northAngle)) * (radius - 14 * scale)};
            list->AddText(fo76mm::ui::theme::Fonts().bold, 14 * scale, {north.x - 5 * scale, north.y - 7 * scale}, accent, "N");
            if (opacity >= 1) return;
            for (int i = firstVertex; i < list->VtxBuffer.Size; ++i) {
                // The dark backing under a solid image would double its opacity.
                const float fade = i < backingEnd ? opacity * (1 - covered) : opacity;
                auto& color = list->VtxBuffer[i].col;
                const auto alpha = static_cast<ImU32>(std::lround(fade * static_cast<float>(color >> IM_COL32_A_SHIFT)));
                color = (color & ~IM_COL32_A_MASK) | alpha << IM_COL32_A_SHIFT;
            }
        }
    }

    void DrawMinimap(MapClient& client, const fusionui::FrameContext& frame) {
        const auto preferences = MapModel::Get().Snapshot().preferences;
        if (!preferences->minimap) return;
        RequestHudUpdate(client.State());
#ifndef FUSIONMAP_PREVIEW
        if (!fusionui::fo4::hud::Visible() || fusionui::IsOpen(MapClient::Get()) || fusionui::IsOpen(MapClient::Settings())) return;
#endif
        fusionui::DrawsHud();
        const mini::Placement layout{frame.width, frame.height, preferences->minimapSize};
        const auto placed = layout.Center({preferences->minimapX, preferences->minimapY});
        const auto& world = client.Model().world;
        const bool indoors = world && world->id.starts_with("interior:");
        DrawLocalMap(client, frame, {{static_cast<float>(placed.x), static_cast<float>(placed.y)}, static_cast<float>(layout.size / 2),
            static_cast<float>(layout.scale), indoors ? preferences->minimapInteriorRange : preferences->minimapRange, preferences->minimapShape, preferences->minimapBorder,
            fo76mm::ui::theme::Ink(), preferences->minimapStyle, preferences->minimapNorthUp,
            static_cast<float>(preferences->minimapOpacity), static_cast<float>(preferences->minimapIconScale), true});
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
