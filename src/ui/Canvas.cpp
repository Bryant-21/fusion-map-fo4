#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"
#include "map/QuestMarkerPresentation.h"

#include "fusionui/GameStyle.h"
#include "fusionui/Kit.h"
#include "fusionui/Paths.h"
#include "map/MapPackLoader.h"
#include "map/MarkerList.h"
#include "map/view/MarkerIconKey.h"
#include "map/view/Palette.h"
#include "ui/MapClient.h"
#include "ui/TopographyRenderer.h"
#include "ui/Theme.h"
#include "ui/NativeDispatch.h"
#include "ui/UiText.h"
#include "map/TerrainRuntime.h"
#ifndef FUSIONMAP_PREVIEW
#include "map/LiveMap.h"
#endif

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>

namespace fo76mm::ui {
    namespace {
        constexpr double kWheelZoom = 1.15;
        constexpr auto kViewSaveDelay = std::chrono::milliseconds(400);
        constexpr double kPulseMs = 1200, kPulseRingDelayMs = 180;
        constexpr int kPulseRepeat = 3;

        ImU32 Col(view::Rgb c, float alpha = 1.0F) {
            return IM_COL32(c.r, c.g, c.b, static_cast<int>(std::clamp(alpha, 0.0F, 1.0F) * 255.0F));
        }

        view::Rgb AccentRgb(std::uint32_t abgr) {
            return {static_cast<int>(abgr & 0xFF), static_cast<int>((abgr >> 8) & 0xFF), static_cast<int>((abgr >> 16) & 0xFF)};
        }

        fusionui::Palette4 ToPalette4(const view::Palette& p) {
            return {Col(p.shadow), Col(p.dim), Col(p.mid), Col(p.bright)};
        }

        ImVec2 ToScreen(const view::View& v, double px, double py) {
            double x = 0, y = 0;
            view::MapToScreen(v, px, py, x, y);
            return {static_cast<float>(x), static_cast<float>(y)};
        }

        void DrawRegionLabels(ImDrawList* list, const UiState& s, view::Viewport vp, const view::VisibilityContext& vis,
                              bool townNames) {
            if (!view::RegionLabelsVisible(view::RelativeZoom(s.view, vp, s.world->mapW, s.world->mapH))) return;
            auto* font = fo76mm::ui::theme::Fonts().bold;
            const float regionSize = static_cast<float>(vp.height / 1080.0) * 36;
            std::vector<std::tuple<std::string, double, double, float, float>> labels;  // name, map x/y, size, y offset
            for (const auto& label : s.world->regionLabels) labels.emplace_back(label.name, label.px, label.py, regionSize, 0.0F);
            if (townNames)
                for (const auto& m : s.markers)
                    if (m.kind == view::MarkerKind::Location && !m.name.empty() && view::ClassifyLocation(m) == "towns" &&
                        view::IsShown(m, vis))
                        labels.emplace_back(m.name, m.px, m.py, regionSize * 0.6F, regionSize);
            std::vector<std::pair<ImVec2, ImVec2>> occupied;
            for (auto& [name, px, py, size, offset] : labels) {
                const float pad = size * 0.25F;
                for (char& c : name) if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
                auto center = ToScreen(s.view, px, py);
                center.y += offset;
                const auto text = font->CalcTextSizeA(size, FLT_MAX, 0, name.c_str());
                const ImVec2 min{center.x - text.x / 2 - pad, center.y - text.y / 2 - pad};
                const ImVec2 max{center.x + text.x / 2 + pad, center.y + text.y / 2 + pad};
                if (max.x < 0 || max.y < 0 || min.x > vp.width || min.y > vp.height) continue;
                if (std::any_of(occupied.begin(), occupied.end(), [&](const auto& box) {
                    return min.x < box.second.x && max.x > box.first.x && min.y < box.second.y && max.y > box.first.y;
                })) continue;
                occupied.emplace_back(min, max);
                list->AddRectFilled(min, max, IM_COL32(16, 18, 17, 85));
                const ImVec2 pos{min.x + pad, min.y + pad};
                list->AddText(font, size, {pos.x + 1, pos.y + 2}, IM_COL32(0, 0, 0, 170), name.c_str());
                list->AddText(font, size, pos, IM_COL32(232, 218, 175, 190), name.c_str());
            }
        }

        void SaveRegionViewNow(UiState& s, view::Viewport vp) {
            s.viewDirty = false;
            if (!s.world || s.world->id.empty()) return;
            const auto saved = view::Save(s.view, vp, s.world->mapW, s.world->mapH);
            if (!view::IsValid(saved)) return;
            if (s.lastSaved && s.lastSaved->x == saved.x && s.lastSaved->y == saved.y && s.lastSaved->zoom == saved.zoom) return;
            s.lastSaved = saved;
            const nlohmann::json payload{{"viewWorld", s.world->id},
                                         {"view", {{"x", saved.x}, {"y", saved.y}, {"zoom", saved.zoom}}}};
            Native("fullScreenMapSetSetting", payload.dump());
        }

        void SyncWorld(MapClient& client, UiState& s, const MapState& model, view::Viewport vp) {
            if (model.world != s.world) {
                if (s.world && s.viewDirty && !model.nuke->active) SaveRegionViewNow(s, vp);
                s.world = model.world;
                s.pins.reset();
                s.hover.reset();
                s.hoverId.clear();
                s.markerHover.clear();
                s.pulse.reset();
                s.dragging = false;
                s.click.reset();
                s.nukeCandidate.reset();
                s.menu.reset();
                s.pinEdit.reset();
                s.confirmClearTrail = false;
                s.haveCentered = false;
                s.lastSaved.reset();
                s.favorites.clear();
                s.baked.clear();
                s.searchMode.clear();
                s.search[0] = '\0';
                s.resultsOpen = false;
                s.favoriteIndex = s.workshopIndex = -1;
                if (!s.world) return;
                s.favorites.insert(s.world->favorites.begin(), s.world->favorites.end());
                s.markerScale = s.world->markerScale;
                s.markerColor = s.world->markerColor;
                s.markerColorize = s.world->markerColorize;
                if (s.world->hasBaked) s.baked = baked::Load(fusionui::PluginAssetDir() / "maps" / s.world->id);
                client.UsePackAtlas(s.world->id, s.world->scenePlugin);
                s.view = {view::CoverScale(vp, s.world->mapW, s.world->mapH), 0, 0};
                if (s.world->savedView) {
                    s.view = view::Restore(*s.world->savedView, vp, s.world->mapW, s.world->mapH);
                    s.haveCentered = true;
                    s.lastSaved = s.world->savedView;
                }
                s.lastView = s.view;
            }
            if (model.waypoint != s.seenWaypoint) {
                s.seenWaypoint = model.waypoint;
                s.waypoint = *model.waypoint;
            }
            if (!s.world) return;
            if (model.pins != s.pins || model.activities != s.activities || s.markers.empty()) {
                s.pins = model.pins;
                s.activities = model.activities;
                const bool current = s.activities->world == s.world->id && s.activities->sequence != 0;
                s.markers = MergeMarkers(*s.world, s.baked, *s.pins, current ? s.activities.get() : nullptr);
            }
            const auto& player = *model.player;
            if (player.show && !s.haveCentered) {
                s.view = view::Initial(player.px, player.py, vp, s.world->mapW, s.world->mapH);
                s.haveCentered = true;
            }
            if (model.showCount != s.seenShow) {
                s.seenShow = model.showCount;
                s.dragging = false;
                s.click.reset();
                s.menu.reset();
                s.travel.reset();
                s.searchMode.clear();
                s.search[0] = '\0';
                s.resultsOpen = false;
                s.hover.reset();
                s.hoverId.clear();
                s.markerHover.clear();
                s.pendingCenterMarker.clear();
            }
            if (model.centerRequests != s.seenCenter) {
                s.seenCenter = model.centerRequests;
                if (player.show) view::CenterOn(s.view, player.px, player.py, vp, s.world->mapW, s.world->mapH);
            }
            if (model.centerMarkerRequests != s.seenCenterMarker) {
                s.seenCenterMarker = model.centerMarkerRequests;
                s.pendingCenterMarker = model.centerMarker;
            }
            if (!s.pendingCenterMarker.empty()) {
                // A location is its exact id; a quest ("a<quest>_") any of its targets.
                const auto& key = s.pendingCenterMarker;
                const auto found = std::find_if(s.markers.begin(), s.markers.end(), [&](const view::Marker& m) {
                    return m.id == key || (key.ends_with('_') && m.id.starts_with(key));
                });
                if (found != s.markers.end()) {
                    CenterAndPulse(s, *found, vp);
                    s.pendingCenterMarker.clear();
                }
            }
            view::Clamp(s.view, vp, s.world->mapW, s.world->mapH);
        }

        const fusionui::Texture* FirstTexture(MapClient& client, std::initializer_list<std::string> candidates) {
            for (const auto& candidate : candidates) {
                std::filesystem::path path(candidate);
                if (!candidate.starts_with("game:") && path.extension() != ".dds") {
                    if (const auto* dds = client.MapTexture(path.replace_extension(".dds").generic_string(), false)) return dds;
                }
                if (const auto* texture = client.MapTexture(candidate, false)) return texture;
            }
            return nullptr;
        }

        // A two-stop gradient map on brightness: FO4's dark water becomes slate and its grey land khaki (tuned on the
        // Commonwealth, Far Harbor and Nuka-World textures), under a fine olive grid with every fourth line stronger.
        void DrawMilitaryMap(ImDrawList* list, const fusionui::Texture& texture, ImVec2 min, ImVec2 max, view::Viewport vp) {
            const fusionui::css::ColorMatrix gradient{{{{0.6969F, 2.3443F, 0.2367F, -0.2433F},
                                                     {0.6437F, 2.1655F, 0.2186F, -0.1633F},
                                                     {0.4193F, 1.4105F, 0.1424F, -0.0267F}}}};
            fusionui::kit::DrawFilteredImage(list, texture, min, max, {&gradient, 1});
            constexpr int kLines = 256;
            const float step = (max.x - min.x) / kLines;
            const int stride = step < 4.0F ? 4 : 1;   // zoomed out: major lines only
            const float left = (std::max)(min.x, 0.0F), right = (std::min)(max.x, static_cast<float>(vp.width));
            const float top = (std::max)(min.y, 0.0F), bottom = (std::min)(max.y, static_cast<float>(vp.height));
            for (int i = 0; i <= kLines; i += stride) {
                const ImU32 color = i % 4 == 0 ? IM_COL32(70, 84, 50, 150) : IM_COL32(70, 84, 50, 70);
                const float x = min.x + (max.x - min.x) * i / kLines;
                const float y = min.y + (max.y - min.y) * i / kLines;
                if (x >= left && x <= right) list->AddLine({x, top}, {x, bottom}, color);
                if (y >= top && y <= bottom) list->AddLine({left, y}, {right, y}, color);
            }
        }

        void DrawMapImage(MapClient& client, ImDrawList* list, const UiState& s, const MapState& model,
                          const view::Palette& pip, view::Viewport vp) {
            const auto& world = *s.world;
            const auto& mode = model.config->mapMode;
            // A world with no map image (Skyrim, Starfield) shows the Relief Atlas topography in every style that would
            // draw that image; where the live world is not shown, Live falls back to the map image, and to the relief.
            const bool drawn = world.image.starts_with(MapPackLoader::kDrawnPrefix);
            const bool realistic = mode == "realistic" && !model.nuke->active && !world.image.starts_with("interior:");
            if (realistic) {
                topo::Bounds captured;
                if (const auto* texture = client.RealisticTexture(captured)) {
                    const auto bounds = topo::Project(captured, world.worldBounds, world.mapW, world.mapH);
                    list->AddImage(texture->Id(), ToScreen(s.view, bounds.left, bounds.top), ToScreen(s.view, bounds.right, bounds.bottom));
                    return;
                }
            }
            const bool topographic = topo::StyleIndex(mode) >= 0 && !model.nuke->active;
            if (topographic) {
                if (const auto* terrain = client.Topography()) {
                    const auto bounds = topo::Project(terrain->bounds, world.worldBounds, world.mapW, world.mapH);
                    if (DrawTopographicImage(list, *client.MapTexture(terrain->image, false),
                            ToScreen(s.view, bounds.left, bounds.top), ToScreen(s.view, bounds.right, bounds.bottom),
                            *terrain, *model.config)) return;
                }
            }
            // A pack's nuke image shows while the player picks a nuke target and shares the map's frame. Worlds
            // without one (FO4 has none) get a military look generated from their own map.
            const fusionui::Texture* nukeTexture = model.nuke->active && !world.nukeImage.empty()
                ? client.MapTexture(world.nukeImage, false) : nullptr;
            const bool military = model.nuke->active && !nukeTexture;
            const fusionui::Texture* texture = nukeTexture;
            if (!texture && !military) {
                if (mode == "custom") {
                    const std::string base = "maps/custom/" + world.id + "/";
                    texture = FirstTexture(client, {base + "map.png", base + "map.jpg", base + world.id + ".png", base + world.id + ".jpg"});
                } else if (mode == "color") {
                    texture = FirstTexture(client, {"maps/colorized/" + world.id + ".png"});
                }
            }
            const bool colorFilter = (mode == "dynamic" || mode == "color") && !texture && !military;
            if (!texture && !drawn) texture = client.MapTexture(world.image);
            // A drawn world's map, and the stand-in while its first whole-world render (minutes) is built.
            bool relief = false;
            if (drawn && !texture && !topographic && !model.nuke->active) {
                if (const auto* terrain = client.Topography()) {
                    auto atlas = *model.config;
                    atlas.mapMode = topo::Styles[0].id;
                    const auto bounds = topo::Project(terrain->bounds, world.worldBounds, world.mapW, world.mapH);
                    relief = DrawTopographicImage(list, *client.MapTexture(terrain->image, false),
                        ToScreen(s.view, bounds.left, bounds.top), ToScreen(s.view, bounds.right, bounds.bottom), *terrain, atlas);
                }
            }

            const ImVec2 min = ToScreen(s.view, 0, 0);
            const ImVec2 max = ToScreen(s.view, world.mapW, world.mapH);
            if (!texture && drawn) {
                // The relief (or nothing) stands in until the terrain render is ready; the notice below shows its progress.
            } else if (!texture) {
                const std::string message = world.image.starts_with("game:")
                    ? i18n::Format("Map image missing: Data/{}", world.image.substr(5))
                    : i18n::Format("Map image missing: Data/F4SE/Plugins/FusionMap/{}", world.image);
                const ImVec2 size = ImGui::CalcTextSize(message.c_str());
                list->AddText({static_cast<float>(vp.width - size.x) / 2, static_cast<float>(vp.height - size.y) / 2},
                              fusionui::kit::theme::Warning, message.c_str());
            } else if (nukeTexture) {
                list->AddImage(texture->Id(), min, max);
            } else if (military) {
                DrawMilitaryMap(list, *texture, min, max, vp);
            } else if (mode == "pip") {
                list->AddRectFilled(min, max, Col(pip.shadow));
                fusionui::kit::DrawPipBoyImage(list, *texture, min, max, Col(pip.shadow), Col(pip.dim));
            } else if (colorFilter) {
                fusionui::kit::DrawColorizedImage(list, *texture, min, max);
            } else {
                list->AddImage(texture->Id(), min, max);
            }
            if (topographic || realistic || (drawn && !texture && !relief && !model.nuke->active)) {
                const auto status = realistic ? client.RealisticStatus() :
                    client.TerrainStatus().empty() ? i18n::Text("Topography could not be drawn.") : client.TerrainStatus();
                const auto notice = relief ? i18n::Format("{} Relief map shown until it is ready.", status) :
                    drawn ? status : i18n::Format("{} Original map shown while unavailable.", status);
                const char* message = notice.c_str();
                const auto size = ImGui::CalcTextSize(message);
                const ImVec2 at{static_cast<float>(vp.width - size.x) / 2, 66 * fusionui::kit::UiScale()};
                list->AddRectFilled({at.x - 10, at.y - 6}, {at.x + size.x + 10, at.y + size.y + 6}, IM_COL32(24, 28, 29, 245), 4);
                list->AddText(at, fusionui::kit::theme::Warning, message);
            }
        }

        void DrawFavoriteBadge(ImDrawList* list, float x, float y, float size, const view::Palette& palette) {
            const float cx = x + size * 0.31F, cy = y - size * 0.31F;
            const float outer = std::clamp(size * 0.18F, 5.0F, 9.0F), inner = outer * 0.45F;
            ImVec2 points[10];
            for (int i = 0; i < 10; ++i) {
                const float radius = i % 2 ? inner : outer;
                const float angle = -std::numbers::pi_v<float> / 2 + static_cast<float>(i) * std::numbers::pi_v<float> / 5;
                points[i] = {cx + std::cos(angle) * radius, cy + std::sin(angle) * radius};
            }
            list->AddConcavePolyFilled(points, 10, Col(palette.bright));
            list->AddPolyline(points, 10, Col(palette.shadow), ImDrawFlags_Closed, 1.5F);
        }

        void DrawCluster(ImDrawList* list, ImVec2 c, std::size_t count, float scale, ImU32 color) {
            list->AddCircleFilled({c.x + 2 * scale, c.y + 2 * scale}, 18 * scale, IM_COL32(0, 0, 0, 204));
            list->AddCircleFilled(c, 17 * scale, IM_COL32(0x18, 0x1C, 0x1D, 255));
            list->AddCircle(c, 17 * scale, color, 0, 2 * scale);
            const auto text = std::to_string(count);
            auto* font = fo76mm::ui::theme::Fonts().bold;
            const ImVec2 size = font->CalcTextSizeA(16 * scale, FLT_MAX, 0, text.c_str());
            list->AddText(font, 16 * scale, {c.x - size.x / 2, c.y - size.y / 2}, color, text.c_str());
        }

        // Pack art in the marker's bands; keys no pack covers fall back to their glyph in the bright band.
        void DrawSharedIcon(ImDrawList* list, std::string_view key, ImVec2 center, float size, const view::Palette& palette,
                            float alpha = 1.0F) {
            if (!fusionui::icons::Draw(list, key, center, size, ToPalette4(palette), alpha))
                fusionui::icons::Draw(list, key, center, size, Col(palette.bright), alpha, true);
        }

        void DrawPulse(ImDrawList* list, UiState& s, const view::Palette& pip, float size) {
            if (!s.pulse) return;
            const double age = std::chrono::duration<double, std::milli>(Clock::now() - s.pulse->start).count();
            if (age >= kPulseMs * kPulseRepeat) {
                s.pulse.reset();
                return;
            }
            const double cycle = std::fmod(age, kPulseMs);
            const double ringMs = kPulseMs - kPulseRingDelayMs;
            const ImVec2 c = ToScreen(s.view, s.pulse->px, s.pulse->py);
            for (const double offset : {0.0, kPulseRingDelayMs}) {
                const double t = (cycle - offset) / ringMs;
                if (t < 0 || t > 1) continue;
                const double eased = 1 - std::pow(1 - t, 2);
                const auto alpha = static_cast<float>(std::pow(1 - t, 1.35));
                const auto radius = static_cast<float>(size * (0.65 + eased * 2.15));
                list->AddCircle(c, radius, Col(pip.shadow, 0.26F * alpha), 0, 5);
                list->AddCircle(c, radius, Col(pip.bright, 0.95F * alpha), 0, 2);
            }
        }

        void DrawObjectiveAreas(ImDrawList* list, const UiState& s, const MapState& model, const view::VisibilityContext& vis) {
            for (const auto& area : model.activities->areas) {
                if (!view::IsShown(area.marker, vis)) continue;
                const ImVec2 c = ToScreen(s.view, area.marker.px, area.marker.py);
                const ImVec2 r{static_cast<float>(area.rx * s.view.s), static_cast<float>(area.ry * s.view.s)};
                const bool selected = s.selectedActivity == area.marker.activity;
                const auto* preset = view::FindColorblindPalette(model.preferences->colorblindPalette);
                const ImU32 fill = preset ? Col(area.marker.hostile ? preset->hostile : preset->quest, selected ? 0.35F : 0.2F) :
                    area.marker.hostile ? IM_COL32(222, 75, 64, 51) : selected ? IM_COL32(245, 204, 92, 89) : IM_COL32(245, 204, 92, 51);
                list->AddEllipseFilled(c, r, fill);
                const ImU32 edge = preset ? Col(area.marker.hostile ? preset->hostile : preset->quest) :
                    area.marker.hostile ? IM_COL32(0xFF, 0x6B, 0x60, 0xFF) : IM_COL32(245, 204, 92, 255);
                list->AddEllipse(c, r, edge, 0, 0,
                                 selected ? 2.0F : 1.0F);
            }
        }

        void DrawTrail(ImDrawList* list, UiState& s, const MapState& model, view::Viewport vp, const view::Palette& palette) {
            if (!model.preferences->showTrail || model.trail->world != s.world->id || model.nuke->active) return;
            const int end = static_cast<int>(s.trailReplay ? s.trailCursor : s.trailTo);
            if (s.view.live || s.trailView.live || s.seenTrail != model.trail || s.trailRenderedFrom != s.trailFrom || s.trailRenderedTo != end ||
                s.trailView.s != s.view.s || s.trailView.tx != s.view.tx ||
                s.trailView.ty != s.view.ty || s.trailViewport.width != vp.width || s.trailViewport.height != vp.height) {
                s.trailLines = s.trailSelection.empty() ? std::vector<view::TrailLine>{} :
                    view::TrailLines(std::span(s.trailSelection).subspan(s.trailFrom, end - s.trailFrom + 1), s.view, vp);
                s.seenTrail = model.trail;
                s.trailView = s.view;
                s.trailViewport = vp;
                s.trailRenderedFrom = s.trailFrom;
                s.trailRenderedTo = end;
            }
            for (const auto& line : s.trailLines) {
                const ImVec2 a{static_cast<float>(line.ax), static_cast<float>(line.ay)};
                const ImVec2 b{static_cast<float>(line.bx), static_cast<float>(line.by)};
                list->AddLine(a, b, IM_COL32(12, 16, 18, 210), 4.0F);
                list->AddLine(a, b, Col(palette.bright, 0.8F), 2.0F);
            }
            if (s.trailReplay && !s.trailSelection.empty()) {
                auto point = s.trailSelection[static_cast<std::size_t>(s.trailCursor)];
                const auto next = static_cast<std::size_t>(s.trailCursor) + 1;
                if (next < s.trailSelection.size() && !s.trailSelection[next].start) {
                    const auto& b = s.trailSelection[next];
                    const double fraction = s.trailCursor - std::floor(s.trailCursor);
                    point.x += static_cast<float>((b.x - point.x) * fraction);
                    point.y += static_cast<float>((b.y - point.y) * fraction);
                }
                const auto at = ToScreen(s.view, point.x, point.y);
                list->AddCircleFilled(at, 7, IM_COL32(12, 16, 18, 240));
                list->AddCircleFilled(at, 4, Col(palette.bright));
            }
        }

        void DrawFog(MapClient& client, ImDrawList* list, UiState& s, const MapState& model) {
            if (!model.preferences->fogOfWar || model.nuke->active) return;
            if (s.seenFog != model.fog || s.fogWorld != s.world || !s.fogTexture) {
                const auto explored = model.fog->world == s.world->id ? std::span<const fog::Rect>(model.fog->explored) : std::span<const fog::Rect>{};
                const auto pixels = fog::Mask(explored, s.world->mapW, s.world->mapH);
                s.fogTexture.Release();
                if (!pixels.empty()) s.fogTexture = client.UploadRgba(512, 512, pixels.data());
                s.seenFog = model.fog;
                s.fogWorld = s.world;
            }
            if (s.fogTexture) list->AddImage(s.fogTexture.Id(), ToScreen(s.view, 0, 0), ToScreen(s.view, s.world->mapW, s.world->mapH));
        }

        void DrawAttackPings(ImDrawList* list, const UiState& s, const MapState& model, float markerSize) {
            if (model.nuke->active || !model.config->layers.locations) return;
            const auto color = view::AttackColor(model.preferences->colorblindPalette == "off" && model.preferences->alternateColors ?
                "alternate" : model.preferences->colorblindPalette);
            const float phase = static_cast<float>(std::fmod(ImGui::GetTime() / 1.6, 1.0));
            for (const auto& workshop : RegionWorkshops(s, model)) {
                if (!workshop.source || !workshop.source->underAttack) continue;
                const auto at = ToScreen(s.view, workshop.entry.px, workshop.entry.py);
                const float base = std::max(16.0F, markerSize * 0.65F);
                list->AddCircle(at, base, Col(color, 0.85F), 32, 2.0F);
                list->AddCircle(at, base + phase * base * 1.5F, Col(color, (1.0F - phase) * 0.8F), 48, 3.0F);
                list->AddText({at.x + base * 0.6F, at.y - base - 12}, Col(color), "!");
            }
        }

        void DrawSupplyLines(ImDrawList* list, const UiState& s, const MapState& model, const view::Palette& pip) {
            if (!model.preferences->showSupplyLines || model.nuke->active) return;
            for (const auto& line : s.world->supplyLines)
                list->AddLine(ToScreen(s.view, line.ax, line.ay), ToScreen(s.view, line.bx, line.by), Col(pip.shadow, 0.72F), 7);
            for (const auto& line : s.world->supplyLines)
                list->AddLine(ToScreen(s.view, line.ax, line.ay), ToScreen(s.view, line.bx, line.by), Col(pip.bright, 0.92F), 3);
        }

        void DrawWaypoint(ImDrawList* list, const UiState& s, const WaypointState& wp, std::uint32_t accent, float scale) {
            if (!wp.show) return;
            const ImVec2 at = ToScreen(s.view, wp.px, wp.py);
            const float unit = 30.0F * scale / 24.0F;
            const ImU32 ink = IM_COL32(0x04, 0x10, 0x0A, 255);
            // The border is a larger pin underneath (grown about the head): a stroked outline spikes past the point.
            for (const auto [color, grow] : {std::pair{ink, 1.16F}, std::pair{static_cast<ImU32>(accent), 1.0F}}) {
                const auto p = [&](float x, float y) {
                    return ImVec2{at.x + (x - 12) * grow * unit, at.y - 30.0F * scale + (8.5F + (y - 8.5F) * grow) * unit};
                };
                list->PathLineTo(p(12, 1.5F));
                list->PathBezierCubicCurveTo(p(8.1F, 1.5F), p(5, 4.6F), p(5, 8.5F));
                list->PathBezierCubicCurveTo(p(5, 13.8F), p(12, 22.5F), p(12, 22.5F));
                list->PathBezierCubicCurveTo(p(12, 22.5F), p(19, 13.8F), p(19, 8.5F));
                list->PathBezierCubicCurveTo(p(19, 4.6F), p(15.9F, 1.5F), p(12, 1.5F));
                list->PathFillConvex(color);
            }
            list->AddCircleFilled({at.x, at.y - 30.0F * scale + 8.5F * unit}, 2.6F * unit, ink);
        }

        // Where an objective shows as its marker; outside it, as an arrow on its edge. One frame for both, so a
        // marker and its arrow never show together.
        struct ObjectiveFrame {
            double left, top, right, bottom;
            bool Contains(ImVec2 p) const { return p.x >= left && p.x <= right && p.y >= top && p.y <= bottom; }
        };
        ObjectiveFrame ObjectiveFrameOf(const fusionui::FrameContext& frame, float scale) {
            const double margin = 20.0 * scale;
            return {margin, margin, frame.width - margin, frame.height - BottomBarHeight() - margin};
        }
        bool IsObjective(const view::Marker& m) { return m.kind == view::MarkerKind::Quest && m.tracked; }

        void DrawEdgeArrows(ImDrawList* list, const UiState& s, const view::VisibilityContext& vis, const ObjectiveFrame& bounds,
                            ImU32 quest, ImU32 waypoint, bool names, float scale) {
            const auto arrow = [&](double px, double py, ImU32 fill, bool isWaypoint, const std::string& name) {
                const ImVec2 at = ToScreen(s.view, px, py);
                double x = at.x, y = at.y;
                if (!view::ClampToEdge(bounds.left, bounds.top, bounds.right, bounds.bottom, x, y)) return;
                const ImVec2 edge{static_cast<float>(x), static_cast<float>(y)};
                const float angle = std::atan2(at.y - edge.y, at.x - edge.x);
                if (isWaypoint) DrawEdgeWaypoint(list, edge, angle, fill, scale);
                else DrawEdgeArrow(list, edge, angle, fill, scale);
                if (names && !name.empty())
                    DrawEdgeArrowLabel(list, edge, name, fill, scale, {static_cast<float>(bounds.left), static_cast<float>(bounds.top)},
                                       {static_cast<float>(bounds.right), static_cast<float>(bounds.bottom)});
            };
            for (const auto& m : s.markers)
                if (IsObjective(m) && view::IsShown(m, vis)) arrow(m.px, m.py, quest, false, m.name);
            if (s.waypoint.show) arrow(s.waypoint.px, s.waypoint.py, waypoint, true, {});
        }

        void DrawTip(ImDrawList* list, const std::string& text, ImVec2 anchor, float markerSize, ImU32 color) {
            auto* font = fo76mm::ui::theme::Fonts().bold;
            const float size = 22.0F * fusionui::kit::TextScale();
            const auto newline = text.find('\n');
            const std::string lines[2] = {text.substr(0, newline), newline == std::string::npos ? "" : text.substr(newline + 1)};
            const float lineHeight = size * 1.2F;
            const float height = lineHeight * (lines[1].empty() ? 1.0F : 2.0F);
            const float bottom = std::max(56.0F + height, anchor.y - markerSize * 0.65F - 4.0F);
            for (int i = 0; i < 2; ++i) {
                if (lines[i].empty()) continue;
                const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0, lines[i].c_str());
                const ImVec2 pos{anchor.x - extent.x / 2, bottom - height + lineHeight * static_cast<float>(i) + (lineHeight - extent.y) / 2};
                for (const ImVec2 offset : {ImVec2{0, 1}, ImVec2{1, 1}, ImVec2{-1, 1}, ImVec2{0, 2}})
                    list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, IM_COL32(0, 0, 0, 220), lines[i].c_str());
                list->AddText(font, size, pos, color, lines[i].c_str());
            }
        }

        std::vector<ImVec2> PinPoints(std::initializer_list<ImVec2> points, ImVec2 origin, float unit) {
            std::vector<ImVec2> out;
            for (const auto p : points) out.push_back({origin.x + p.x * unit, origin.y + p.y * unit});
            return out;
        }

        void HandleMouse(UiState& s, view::Viewport vp, bool canvasHovered) {
            if (s.nukeCandidate) return;  // a chosen strike target freezes pan and zoom
            const auto& io = ImGui::GetIO();
            const auto& world = *s.world;
            // A press outside an open marker menu only closes it (DrawMarkerMenu); it neither pans nor picks.
            if (canvasHovered && !s.menu && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                s.dragging = true;
                s.draggedFar = false;
                s.downTwice = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                s.downX = s.lastX = io.MousePos.x;
                s.downY = s.lastY = io.MousePos.y;
                s.hover.reset();
                s.hoverId.clear();
            }
            if (s.dragging) {
                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    s.dragging = false;
                    if (!s.draggedFar) s.click = UiState::Click{io.MousePos.x, io.MousePos.y, s.downTwice};
                } else if (io.MousePos.x != s.lastX || io.MousePos.y != s.lastY) {
                    s.view.tx += io.MousePos.x - s.lastX;
                    s.view.ty += io.MousePos.y - s.lastY;
                    s.lastX = io.MousePos.x;
                    s.lastY = io.MousePos.y;
                    view::Clamp(s.view, vp, world.mapW, world.mapH);
                    if (std::fabs(io.MousePos.x - s.downX) + std::fabs(io.MousePos.y - s.downY) > 6) s.draggedFar = true;
                }
            }
            if (canvasHovered && io.MouseWheel != 0)
                view::ZoomAt(s.view, io.MouseWheel > 0 ? kWheelZoom : 1 / kWheelZoom, io.MousePos.x, io.MousePos.y, vp,
                             world.mapW, world.mapH);
        }

        void TrackViewSave(UiState& s, const MapState& model, view::Viewport vp) {
            const auto& v = s.view;
            if (v.s != s.lastView.s || v.tx != s.lastView.tx || v.ty != s.lastView.ty) {
                s.lastView = v;
                s.viewDirty = true;
                s.viewChanged = Clock::now();
            }
            if (s.viewDirty && !model.nuke->active && Clock::now() - s.viewChanged >= kViewSaveDelay) SaveRegionViewNow(s, vp);
        }

        // A drawn world (no map image) shows the game's own world-map mode: the whole world's LOD with the current
        // weather, seen through a camera this view's pan and zoom place. The drawn map stays until the camera is there.
        bool UpdateLive(MapClient& client, UiState& s, const MapState& model, view::Viewport vp) {
            s.view.live = nullptr;
            s.view.maxScale = view::kMaxScale;
#ifdef FUSIONMAP_PREVIEW
            (void)client, (void)model, (void)vp;
            return false;
#else
            if (client.IsPipboy()) return false;
            const auto& world = *s.world;
            const auto& b = world.worldBounds;
            // The Live style, and the styles that would draw a map image a drawn world does not have.
            const auto& mode = model.config->mapMode;
            const bool style = mode == "live" ||
                (world.image.starts_with(MapPackLoader::kDrawnPrefix) && mode != "realistic" && topo::StyleIndex(mode) < 0);
            const bool wanted = style && !world.image.starts_with("interior:") && !model.nuke->active && b.Valid();
            const auto lens = live::Current();
            if (!wanted || !lens || lens->pack != world.id) {
                live::Request(wanted ? world.id : std::string(), std::nullopt);
                return false;
            }
            const maptf::Affine affine{b.left, b.top, world.mapW / (b.right - b.left), world.mapH / (b.top - b.bottom)};
            view::ClampLiveZoom(s.view, vp, world.mapW, world.mapH, view::LiveMaxScale(lens->lens, vp, affine));
            const auto raster = topo::RuntimeConfigured()
                ? topo::RequestTerrain({world.worldspace, world.terrainPlugin, world.terrainObject, b}) : nullptr;
            double cx = 0, cy = 0;
            maptf::AffinePixelToWorld(affine, (vp.width / 2 - s.view.tx) / s.view.s, (vp.height / 2 - s.view.ty) / s.view.s, cx, cy);
            // Skyrim's ground follow: the camera eases to the height under the screen centre.
            if (s.liveGroundWorld != s.world.get()) {
                s.liveGroundWorld = s.world.get();
                s.liveGround = std::numeric_limits<double>::quiet_NaN();
            }
            if (const auto target = raster ? topo::SampleHeight(*raster, cx, cy) : std::nullopt)
                s.liveGround = std::isnan(s.liveGround) ? *target : std::lerp(s.liveGround, *target, 1.0 - std::exp(-4.0 * ImGui::GetIO().DeltaTime));
            const double ground = std::isnan(s.liveGround) ? 0.0 : s.liveGround;
            const double lowest = raster && raster->terrain.width ? std::min<double>(raster->terrain.minHeight, ground) : ground - 50000;
            live::Request(world.id, view::FrameLivePose(s.view, vp, affine, lens->lens, ground, lowest));
            if (!lens->ready || !live::ReadProjection(s.liveProjection)) return false;
            auto& projection = s.liveProjection;
            projection.width = vp.width;
            projection.height = vp.height;
            projection.affine = affine;
            projection.groundZ = ground;
            projection.ground = nullptr;
            if (raster) projection.ground = [raster, ground](double x, double y) { return topo::SampleHeight(*raster, x, y).value_or(ground); };
            s.view.live = &projection;
            return true;
#endif
        }
    }

    view::Viewport ViewportOf(const fusionui::FrameContext& frame) { return {frame.width, frame.height}; }

    ImU32 ObjectiveArrowInk(std::string_view colorblindPalette) { return Col(view::QuestPaletteFor(colorblindPalette).bright); }

    void DrawEdgeArrowLabel(ImDrawList* list, ImVec2 arrow, const std::string& text, ImU32 color, float scale, ImVec2 min, ImVec2 max) {
        auto* font = fo76mm::ui::theme::Fonts().bold;
        const float size = 16.0F * scale;
        const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, 0, text.c_str());
        const float gap = 16.0F * scale;
        const float y = arrow.y + gap + extent.y > max.y ? arrow.y - gap - extent.y : arrow.y + gap;
        const float x = std::clamp(arrow.x - extent.x / 2, min.x, std::max(min.x, max.x - extent.x));
        for (const ImVec2 offset : {ImVec2{0, 1}, ImVec2{1, 1}, ImVec2{-1, 1}, ImVec2{0, 2}})
            list->AddText(font, size, {x + offset.x, y + offset.y}, IM_COL32(0, 0, 0, 220), text.c_str());
        list->AddText(font, size, {x, y}, color, text.c_str());
    }

    namespace {
        constexpr ImU32 kEdgeInk = IM_COL32(0x18, 0x1C, 0x1D, 255);
        constexpr ImU32 kEdgeShadow = IM_COL32(0, 0, 0, 170);

        // Points in units of `scale` along (u) and across (v) the direction `angle` points, around `at`.
        auto EdgeFrame(ImVec2 at, float angle, float scale) {
            const float c = std::cos(angle), sn = std::sin(angle);
            return [=](float u, float v, float drop = 0) {
                return ImVec2{at.x + (c * u - sn * v) * scale + drop, at.y + (sn * u + c * v) * scale + drop};
            };
        }
    }

    void DrawEdgeWaypoint(ImDrawList* list, ImVec2 at, float angle, ImU32 fill, float scale) {
        const auto P = EdgeFrame(at, angle, scale);
        constexpr float head = -5;
        // The border is a larger pin underneath: a stroked outline spikes past the sharp point.
        for (const auto [color, radius, tip] : {std::tuple{kEdgeInk, 8.4F, 13.0F}, std::tuple{fill, 7.0F, 11.0F}}) {
            const float tangent = std::acos(radius / (tip - head));
            std::array<ImVec2, 18> pin;
            pin[0] = P(tip, 0);
            for (int i = 0; i < 17; ++i) {
                const float t = tangent + (2 * std::numbers::pi_v<float> - 2 * tangent) * static_cast<float>(i) / 16;
                pin[i + 1] = P(head + radius * std::cos(t), radius * std::sin(t));
            }
            list->AddConvexPolyFilled(pin.data(), static_cast<int>(pin.size()), color);
        }
        list->AddCircleFilled(P(head, 0), 2.6F * scale, kEdgeInk);
    }

    // One arrow per Fusion style, all our own shapes.
    void DrawEdgeArrow(ImDrawList* list, ImVec2 at, float angle, ImU32 fill, float scale) {
        const auto P = EdgeFrame(at, angle, scale);
        const ImU32 shadow = kEdgeShadow, edge = kEdgeInk;
        const float d = 2.0F * scale;
        switch (theme::Look()) {
        case theme::Family::NewVegas:  // the Pip-Boy 3000's vector outline
            list->AddTriangle(P(14, 0), P(-10, 8), P(-10, -8), fill, 2.5F * scale);
            break;
        case theme::Family::Skyrim:  // a compass needle with a diamond tail
            list->AddTriangleFilled(P(16, 0, d), P(-3, 5, d), P(-3, -5, d), shadow);
            list->AddTriangleFilled(P(16, 0), P(-3, 5), P(-3, -5), fill);
            list->AddTriangle(P(16, 0), P(-3, 5), P(-3, -5), edge, 1.2F * scale);
            list->AddQuadFilled(P(-3, 0), P(-8, 4), P(-13, 0), P(-8, -4), fill);
            list->AddQuad(P(-3, 0), P(-8, 4), P(-13, 0), P(-8, -4), edge, 1.2F * scale);
            break;
        case theme::Family::Starfield:  // a thin ring holding a small pointer
            list->AddCircle(at, 12.0F * scale, fill, 32, 1.5F * scale);
            list->AddTriangleFilled(P(9, 0), P(-6, 4.5F), P(-6, -4.5F), fill);
            break;
        default:  // the fo4 and fo76 styles: a notched dart
            for (const auto [color, drop] : {std::pair{shadow, d}, std::pair{fill, 0.0F}}) {
                const ImVec2 dart[4]{P(13, 0, drop), P(-11, 11, drop), P(-5, 0, drop), P(-11, -11, drop)};
                list->AddConcavePolyFilled(dart, 4, color);
            }
            const ImVec2 outline[4]{P(13, 0), P(-11, 11), P(-5, 0), P(-11, -11)};
            list->AddPolyline(outline, 4, edge, ImDrawFlags_Closed, 1.3F * scale);
            break;
        }
    }

    void DrawPlayerIcon(ImDrawList* list, ImVec2 center, double heading, const view::Palette& palette, float scale) {
        const float unit = 26.0F * scale / 24.0F;
        const float angle = static_cast<float>(heading * std::numbers::pi / 180.0);
        const float cs = std::cos(angle), sn = std::sin(angle);
        const ImVec2 arrow[] = {{12, 1}, {21, 22}, {12, 17}, {3, 22}};
        ImVec2 points[4];
        for (int i = 0; i < 4; ++i) {
            const float x = (arrow[i].x - 12) * unit, y = (arrow[i].y - 12) * unit;
            points[i] = {center.x + x * cs - y * sn, center.y + x * sn + y * cs};
        }
        list->AddConcavePolyFilled(points, 4, Col(palette.bright));
        list->AddPolyline(points, 4, Col(palette.shadow), ImDrawFlags_Closed, 1.4F * unit);
    }

    bool DrawBuiltinIcon(ImDrawList* list, std::string_view sym, ImVec2 center, float size, float alpha,
                         std::string_view colorblindPalette, bool tracked, bool mainQuest) {
        constexpr std::string_view kPin = "b21_Pin_";
        const bool pin = sym.starts_with(kPin);
        // The fo76 style draws every quest target as the stemless square.
        const bool fo76Quest = fusionui::fo76::theme::Fo76Inks() && sym.starts_with("fo4_Quest");
        const auto shape = fo76Quest ? quest_marker::Shape::Square : quest_marker::SelectShape(sym, mainQuest);
        if (!pin && shape == quest_marker::Shape::None) return false;
        const float unit = size / 32.0F;
        const ImVec2 o{center.x - size / 2, center.y - size / 2};
        const auto a = static_cast<int>(std::clamp(alpha, 0.0F, 1.0F) * 255.0F);
        if (!pin) {
            // The HUD's main quest square (no stem, unlike the compass).
            DrawSharedIcon(list, "hud.quest.main", center, size,
                           tracked ? view::QuestPaletteFor(colorblindPalette) : view::MutedPalette, alpha);
            return true;
        }
        const auto* preset = view::FindColorblindPalette(colorblindPalette);
        const ImU32 light = preset ? Col(preset->quest, alpha) : IM_COL32(0xFF, 0xFF, 0xCB, a);
        const ImU32 dark = IM_COL32(0x18, 0x1C, 0x1D, a);
        const auto rect = [&](float x0, float y0, float x1, float y1) {
            list->AddRectFilled({o.x + x0 * unit, o.y + y0 * unit}, {o.x + x1 * unit, o.y + y1 * unit}, dark);
        };
        const auto category = sym.substr(kPin.size());
        const auto tag = PinPoints({{3, 2}, {29, 2}, {29, 28}, {20, 28}, {16, 32}, {12, 28}, {3, 28}}, o, unit);
        list->AddConcavePolyFilled(tag.data(), static_cast<int>(tag.size()), light);
        list->AddPolyline(tag.data(), static_cast<int>(tag.size()), dark, ImDrawFlags_Closed, 2 * unit);
        if (category == "loot") {
            rect(8, 11, 24, 24);
            rect(12, 6, 20, 10);
        } else if (category == "return") {
            const auto arrow = PinPoints({{15, 7}, {7, 15}, {15, 23}, {15, 18}, {24, 18}, {24, 12}, {15, 12}}, o, unit);
            list->AddConcavePolyFilled(arrow.data(), static_cast<int>(arrow.size()), dark);
        } else if (category == "home") {
            const auto house = PinPoints({{6, 14}, {16, 5}, {26, 14}, {23, 14}, {23, 25}, {18, 25}, {18, 18}, {14, 18}, {14, 25}, {9, 25}, {9, 14}}, o, unit);
            list->AddConcavePolyFilled(house.data(), static_cast<int>(house.size()), dark);
        } else {
            rect(10, 8, 22, 11);
            rect(10, 14, 22, 17);
            rect(10, 20, 18, 23);
        }
        return true;
    }

    void DrawActorIcon(ImDrawList* list, const view::Marker& m, const view::ActorFilters& filters, ImVec2 center, float size,
                       const view::Palette& palette) {
        DrawSharedIcon(list, view::ActorIconKey(m, filters), center, size, palette);
    }

    view::PaletteContext MakePaletteContext(const UiState& s, const MapState& model) {
        view::PaletteContext ctx{view::PaletteFromColor(AccentRgb(view::ResolveColor(s.markerColor, model.hudColor, model.accent))), std::nullopt, s.markerColorize,
                                 model.preferences->alternateColors, model.preferences->colorblindPalette};
        if (const auto* preset = view::FindColorblindPalette(ctx.colorblindPalette)) ctx.pip = view::PaletteFromColor(preset->location);
        // The fo76 colour scheme's own look; a custom icon colour stays the player's choice.
        if (fusionui::fo76::theme::Fo76Inks() && !view::ParseColor(s.markerColor)) ctx.world = view::PaletteFromColor(view::Fo76LocationBlue);
        return ctx;
    }

    float CurrentMarkerSize(const UiState& s, view::Viewport vp) {
        if (!s.world) return 0;
        const double relZoom = view::RelativeZoom(s.view, vp, s.world->mapW, s.world->mapH);
        return static_cast<float>(view::MarkerScreenSize(vp.height, std::clamp(s.markerScale, 0.25, 4.0), relZoom));
    }

    bool ValidMapPoint(const UiState& s, double px, double py) {
        return s.world && std::isfinite(px) && std::isfinite(py) && px >= 0 && py >= 0 && px <= s.world->mapW &&
               py <= s.world->mapH;
    }

    bool IsFavorite(const UiState& s, const view::Marker& m) {
        return !view::IsActivity(m) && m.kind != view::MarkerKind::Actor && m.kind != view::MarkerKind::Pin &&
               !m.favoriteKey.empty() && s.favorites.contains(m.favoriteKey);
    }

    view::VisibilityContext MakeVisibility(const UiState& s, const MapState& model) {
        view::VisibilityContext vis;
        vis.layers = model.config->layers;
        vis.showAll = model.config->showAll;
        vis.nukeTargeting = model.nuke->active;
        vis.playerWorld = s.world ? s.world->playerWorld : true;
        vis.discovery = model.discovery.get();
        const auto& prefs = *model.preferences;
        vis.actors = {prefs.friendly, prefs.enemies, prefs.companions, prefs.legendaryOnly, prefs.detectedOnly, prefs.corpses, prefs.vendors};
        vis.locationCategories = prefs.locationCategories;
        vis.doors = prefs.interiorDoors || !s.world || !s.world->id.starts_with("interior:");
        vis.isSupplyLocation = [&s](const view::Marker& m) {
            if (!s.world || m.kind == view::MarkerKind::Actor || m.kind == view::MarkerKind::Pin) return false;
            return std::any_of(s.world->supplyPoints.begin(), s.world->supplyPoints.end(), [&m](const auto& p) {
                const double dx = m.px - p.first, dy = m.py - p.second;
                return dx * dx + dy * dy <= 4;
            });
        };
        return vis;
    }

    void CenterAndPulse(UiState& s, const view::Marker& m, view::Viewport vp) {
        if (!s.world) return;
        view::CenterOn(s.view, m.px, m.py, vp, s.world->mapW, s.world->mapH);
        s.pulse = UiState::Pulse{m.px, m.py, Clock::now()};
    }

    std::vector<const view::Marker*> LocationGroup(const UiState& s, const MapState& model, std::string_view mode) {
        const auto vis = MakeVisibility(s, model);
        std::vector<const view::Marker*> group;
        for (const auto& m : s.markers) {
            const bool member = mode == "favorites" ? IsFavorite(s, m) && view::NormalLocationVisible(m, vis)
                                                    : m.kind != view::MarkerKind::Quest && vis.isSupplyLocation(m);
            if (member) group.push_back(&m);
        }
        std::stable_sort(group.begin(), group.end(), [](const view::Marker* a, const view::Marker* b) { return a->name < b->name; });
        return group;
    }

    void DrawCanvas(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        const auto vp = ViewportOf(frame);
        SyncWorld(client, s, model, vp);
        SyncNuke(s, model);
        SyncTrail(s, model);

        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({frame.width, frame.height});
        ImGui::Begin("##canvas", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav |
                         ImGuiWindowFlags_NoScrollWithMouse);
        auto* list = ImGui::GetWindowDrawList();
        const bool hovered = !s.options && ImGui::IsWindowHovered();
        if (!s.world) {
            list->AddRectFilled({0, 0}, {frame.width, frame.height}, fusionui::kit::theme::Viewport);
            ImGui::End();
            return;
        }

        HandleMouse(s, vp, hovered);
        const bool live = UpdateLive(client, s, model, vp);
        TrackViewSave(s, model, vp);

        const auto pip = view::PaletteFromColor(AccentRgb(model.accent));
        // Live, the game's frame is the map; fog of war is a flat image that would not follow the tilt.
        if (!live) {
            list->AddRectFilled({0, 0}, {frame.width, frame.height}, fusionui::kit::theme::Viewport);
            DrawMapImage(client, list, s, model, pip, vp);
            DrawFog(client, list, s, model);
        }
        DrawInfestations(client, list, s, model);

        const auto vis = MakeVisibility(s, model);
        const auto& prefs = *model.preferences;
        DrawRegionLabels(list, s, vp, vis, prefs.townNames);
        const auto paletteCtx = MakePaletteContext(s, model);

        const double relZoom = view::RelativeZoom(s.view, vp, s.world->mapW, s.world->mapH);
        const float markerSize = CurrentMarkerSize(s, vp);
        const float actorSize = static_cast<float>(view::ActorScreenSize(vp.height));
        const float scale = fusionui::kit::UiScale();
        const auto objectives = ObjectiveFrameOf(frame, scale);

        DrawObjectiveAreas(list, s, model, vis);
        DrawZones(client, list, s, model, frame);
        DrawTrail(list, s, model, vp, view::QuestPaletteFor(prefs.colorblindPalette));
        DrawSupplyLines(list, s, model, paletteCtx.pip);
        s.drawn = view::GroupMarkers(s.markers, vis, s.view, vp, relZoom, prefs.clusters);
        std::optional<std::size_t> hover;
        if (hovered && !s.dragging) {
            const auto& io = ImGui::GetIO();
            hover = view::MarkerAt(s.drawn, vis, s.view, io.MousePos.x, io.MousePos.y, markerSize, actorSize,
                                   [&client](std::string_view sym) { return client.MarkerKey(sym); });
        }
        const std::string hoverId = hover ? s.drawn[*hover].id : std::string();
        if (hoverId != s.hoverId) {
            s.hoverId = hoverId;
            if (hover) Native("fullScreenMapMarkerHover");
        }
        s.hover = hover;
        if (hover) s.markerHover.try_emplace(hoverId, 0.0F);
        const float ease = 1.0F - std::exp(-16.0F * ImGui::GetIO().DeltaTime);
        for (auto it = s.markerHover.begin(); it != s.markerHover.end();) {
            const bool active = hover && it->first == hoverId;
            it->second = std::lerp(it->second, active ? 1.0F : 0.0F, ease);
            if (!active && it->second < 0.001F) it = s.markerHover.erase(it);
            else ++it;
        }
        for (const auto& m : s.drawn) {
            const ImVec2 c = ToScreen(s.view, m.px, m.py);
            const auto animation = s.markerHover.find(m.id);
            const float hoverScale = animation == s.markerHover.end() ? 1.0F : 1.0F + 0.12F * animation->second;
            const float iconSize = markerSize * hoverScale;
            if (m.kind == view::MarkerKind::Cluster) {
                DrawCluster(list, c, m.members.size(), scale * hoverScale, Col(paletteCtx.pip.bright));
                continue;
            }
            const auto palette = view::MarkerPalette(m, vis, paletteCtx);
            if (m.kind == view::MarkerKind::Actor) {
                DrawActorIcon(list, m, vis.actors, c, actorSize * hoverScale, palette);
                continue;
            }
            if (IsObjective(m) && !objectives.Contains(c)) continue;  // its edge arrow shows instead
            const float half = iconSize / 2;
            if (c.x + half < 0 || c.y + half < 0 || c.x - half > frame.width || c.y - half > frame.height) continue;
            const float alpha = view::MarkerAlpha(m, vis);
            if (DrawBuiltinIcon(list, m.sym, c, iconSize, alpha, prefs.colorblindPalette, m.tracked, m.mainQuest)) continue;
            const ImVec2 iconCenter{c.x, view::IconCenterY(client.MarkerKey(m.sym), c.y, iconSize)};
            if (!client.DrawMarkerIcon(list, m.sym, iconCenter, iconSize, ToPalette4(palette), alpha))
                list->AddCircleFilled(c, iconSize * 0.25F, Col(palette.bright, alpha));
            if (IsFavorite(s, m)) DrawFavoriteBadge(list, c.x, c.y, iconSize, view::QuestPaletteFor(prefs.colorblindPalette));
        }
        DrawAttackPings(list, s, model, markerSize);
        DrawPulse(list, s, paletteCtx.pip, markerSize);
        if (model.player->show) DrawPlayerIcon(list, ToScreen(s.view, model.player->px, model.player->py), model.player->deg, paletteCtx.pip, scale);
        if (objectives.Contains(ToScreen(s.view, s.waypoint.px, s.waypoint.py))) DrawWaypoint(list, s, s.waypoint, Col(paletteCtx.pip.bright), scale);
        DrawEdgeArrows(list, s, vis, objectives, ObjectiveArrowInk(prefs.colorblindPalette), Col(paletteCtx.pip.bright), prefs.arrowQuestNames, scale);
        DrawNukeAim(list, s, model, frame);

        // A quest / workshop preview anchored on this marker replaces its tooltip.
        const bool previewed = hover && s.cardPreview && s.activityAnchor && !s.activityAnchor->list &&
                               s.activityAnchor->id == s.drawn[*hover].id;
        if (hover && !previewed) {
            const auto& m = s.drawn[*hover];
            const auto palette = view::MarkerPalette(m, vis, paletteCtx);
            DrawTip(ImGui::GetForegroundDrawList(), view::TipText(m, vis), ToScreen(s.view, m.px, m.py),
                    m.kind == view::MarkerKind::Actor ? actorSize : markerSize, Col(palette.bright));
        }
        ImGui::End();
    }
}
