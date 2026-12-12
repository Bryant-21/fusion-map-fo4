#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        using Item = UiState::MenuItem;

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }

        bool CanFavorite(const view::Marker& m) {
            return !view::IsActivity(m) && m.kind != view::MarkerKind::Actor && m.kind != view::MarkerKind::Pin &&
                   !m.favoriteKey.empty();
        }

        void OpenMenu(UiState& s, float x, float y, std::string title, std::vector<Item> items) {
            s.menu = UiState::Menu{std::move(title), x, y, std::move(items)};
        }

        std::vector<view::Marker> MarkersAtPoint(const UiState& s, const view::VisibilityContext& vis, float x, float y,
                                                 float markerSize) {
            // On screen, like Markers' MarkerAt: the live map's tilt squeezes map distances unevenly.
            const double radius = markerSize * 0.65 + 6;
            std::vector<view::Marker> hits;
            for (const auto& m : s.drawn) {
                double sx = 0, sy = 0;
                view::MapToScreen(s.view, m.px, m.py, sx, sy);
                const double dx = sx - x, dy = sy - y;
                if (m.kind != view::MarkerKind::Actor && view::IsShown(m, vis) && dx * dx + dy * dy <= radius * radius)
                    hits.push_back(m);
            }
            return hits;
        }

        void BuildLocationMenu(UiState& s, const MapState& model, const view::Marker& m, float x, float y, view::Viewport vp) {
            if (m.kind == view::MarkerKind::Pin) {
                OpenPinEditor(s, m.px, m.py, m.name, PinIdOf(m), m.pinCategory);
                return;
            }
            if (m.kind == view::MarkerKind::Cluster) {
                std::vector<Item> items;
                for (const auto index : m.members) {
                    const auto member = s.markers[index];
                    items.push_back({member.name, true, [&s, model, member, x, y, vp] { OpenLocationMenu(s, model, member, x, y, vp); }});
                }
                OpenMenu(s, x, y, m.name, std::move(items));
                return;
            }
            // Actors keep their hover tooltip; quest and event markers open their activity card.
            if (m.kind == view::MarkerKind::Actor) {
                s.menu.reset();
                return;
            }
            if (!m.activity.empty()) {
                s.menu.reset();
                OpenActivity(s, model, m.activity, m.id, UiState::ActivityAnchor{false, m.id}, vp);
                return;
            }
            const auto vis = MakeVisibility(s, model);
            const bool canTravel = view::CanTravel(m, vis, model.config->fastTravelAll, model.config->fastTravelAllowed);
            std::vector<Item> items;
            if (!m.interior.empty()) {
                items.push_back({i18n::Text("Fast Travel: Exterior"), canTravel, [&s, model, m] { TravelTo(s, model, m, false); }, true});
                items.push_back({i18n::Format("Fast Travel: {}", m.interior), canTravel, [&s, model, m] { TravelTo(s, model, m, true); }, true});
            } else if (m.id != view::PowerArmorId) {
                items.push_back({i18n::Text("Fast Travel"), canTravel, [&s, model, m] { TravelTo(s, model, m, false); }, true});
            }
            const auto afterTravel = static_cast<std::ptrdiff_t>(items.size());
            items.push_back({i18n::Text("Add Marker"), s.world->playerWorld, [&s, m] { AddWaypointAt(s, m.px, m.py); }});
            items.push_back({i18n::Text("Save named pin"), true, [&s, m] { OpenPinEditor(s, m.px, m.py, m.name); }});
            if (const auto* workshop = WorkshopForMarker(m, RegionWorkshops(s, model))) {
                const auto id = workshop->entry.id;
                items.insert(items.begin() + afterTravel, {i18n::Text("Workshop details"), true, [&s, model, id, m, vp] {
                                                 OpenActivity(s, model, id, {}, UiState::ActivityAnchor{false, m.id}, vp);
                                             }});
            }
            if (const auto* raid = model.activities ? RaidForMarker(*model.activities, m.id) : nullptr) {
                const bool ready = model.activities->raids.ready && !model.nuke->active;
                const auto launch = [](int choice) {
                    return [choice] { Native("fullScreenMapLaunchMission", nlohmann::json{{"kind", "raids"}, {"choice", choice}}.dump()); };
                };
                const auto* abandon = RaidAbandonForMarker(*model.activities, m.id);
                if (abandon) items.insert(items.begin() + afterTravel, {abandon->label, ready, launch(abandon->id)});
                items.insert(items.begin() + afterTravel, {abandon ? i18n::Format("Resume raid: {}", raid->label) : i18n::Format("Start raid: {}", raid->label), ready, launch(raid->id)});
            }
            if (CanFavorite(m)) items.push_back({IsFavorite(s, m) ? i18n::Text("Remove Favorite") : i18n::Text("Add Favorite"), true, [&s, m] { ToggleFavorite(s, m); }});
            OpenMenu(s, x, y, view::TipText(m, vis, MakeClock(model)), std::move(items));
            if (canTravel && model.preferences->paidTravel && !model.config->freeTravel) {
                s.menu->travelRequest = ++s.travelSequence;
                Native("fullScreenMapTravel", nlohmann::json{{"id", m.id}, {"world", s.world->id},
                    {"ftAll", model.config->fastTravelAll}, {"request", s.menu->travelRequest}, {"previewOnly", true}}.dump());
            }
        }

        void OpenMapMenu(UiState& s, float x, float y) {
            double px = 0, py = 0;
            view::ScreenToMap(s.view, x, y, px, py);
            std::vector<Item> items{{i18n::Text("Add Marker"), s.world->playerWorld, [&s, px, py] { AddWaypointAt(s, px, py); }},
                                    {i18n::Text("Save named pin"), ValidMapPoint(s, px, py), [&s, px, py] { OpenPinEditor(s, px, py); }}};
            if (s.waypoint.show) items.push_back({i18n::Text("Remove Marker"), true, [&s] { ClearWaypoint(s); }});
            OpenMenu(s, x, y, {}, std::move(items));
        }

        void HandleClick(const MapClient& client, UiState& s, const MapState& model, const fusionui::FrameContext& f) {
            const auto click = *s.click;
            s.click.reset();
            if (model.nuke->active) {
                double px = 0, py = 0;
                view::ScreenToMap(s.view, click.x, click.y, px, py);
                ChooseNukeTarget(s, model, px, py);
                return;
            }
            if (click.twice && WaypointAt(s, click.x, click.y, Px(f))) {
                s.menu.reset();
                ClearWaypoint(s);
                return;
            }
            const auto vp = ViewportOf(f);
            const auto vis = MakeVisibility(s, model);
            const float markerSize = CurrentMarkerSize(s, vp);
            const auto hovered = view::MarkerAt(s.drawn, vis, s.view, click.x, click.y, markerSize, view::ActorScreenSize(vp.height),
                                                [&client](std::string_view sym) { return client.MarkerKey(sym); });
            if (hovered && s.drawn[*hovered].kind == view::MarkerKind::Actor) {
                s.menu.reset();
                return;
            }
            const auto overlaps = MarkersAtPoint(s, vis, click.x, click.y, markerSize);
            if (overlaps.size() > 1) {
                std::vector<Item> items;
                for (const auto& m : overlaps) {
                    const std::string label = m.kind == view::MarkerKind::Event ? i18n::Format("Event: {}", m.name)
                                              : m.kind == view::MarkerKind::Quest ? i18n::Format("Quest: {}", m.name) : m.name;
                    items.push_back({label, true, [&s, model, m, click, vp] { OpenLocationMenu(s, model, m, click.x, click.y, vp); }});
                }
                OpenMenu(s, click.x, click.y, i18n::Text("Select map item"), std::move(items));
                return;
            }
            if (!overlaps.empty()) {
                const auto& m = overlaps.front();
                if (click.twice && m.interior.empty() &&
                    view::CanTravel(m, vis, model.config->fastTravelAll, model.config->fastTravelAllowed)) {
                    s.menu.reset();
                    TravelTo(s, model, m, false);
                    return;
                }
                OpenLocationMenu(s, model, m, click.x, click.y, vp);
                return;
            }
            // An objective area selects its quest anywhere inside it, and never travels.
            if (const auto* area = AreaAt(s, model, click.x, click.y)) {
                s.menu.reset();
                OpenActivity(s, model, area->marker.activity, area->marker.id, UiState::ActivityAnchor{false, area->marker.id}, vp);
                return;
            }
            OpenMapMenu(s, click.x, click.y);
        }
    }

    void OpenLocationMenu(UiState& s, const MapState& model, const view::Marker& m, float x, float y, view::Viewport vp) {
        BuildLocationMenu(s, model, m, x, y, vp);
    }

    bool WaypointAt(const UiState& s, float x, float y, float scale) {
        if (!s.waypoint.show) return false;
        double wx = 0, wy = 0;
        view::MapToScreen(s.view, s.waypoint.px, s.waypoint.py, wx, wy);
        return std::abs(x - wx) <= 18 * scale && y >= wy - 36 * scale && y <= wy + 6 * scale;
    }

    void AddWaypointAt(UiState& s, double px, double py) {
        if (!s.world || !s.world->playerWorld || !ValidMapPoint(s, px, py)) return;
        s.waypoint = {true, px, py};
        Native("fullScreenMapAddWaypoint", nlohmann::json{{"px", px}, {"py", py}}.dump());
    }

    void ClearWaypoint(UiState& s) {
        s.waypoint.show = false;
        Native("fullScreenMapClearWaypoint");
    }

    void ToggleFavorite(UiState& s, const view::Marker& m) {
        if (m.favoriteKey.empty()) return;
        if (!s.favorites.erase(m.favoriteKey)) s.favorites.insert(m.favoriteKey);
        s.favoriteIndex = -1;
        if (!s.world || s.world->settingsKey.empty()) return;
        std::vector<std::string> keys(s.favorites.begin(), s.favorites.end());
        std::sort(keys.begin(), keys.end());
        Native("fullScreenMapSetSetting", nlohmann::json{{"favoriteWorld", s.world->settingsKey}, {"favorites", keys}}.dump());
    }

    void DrawMarkerMenu(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (!s.world || s.options) return;
        if (s.click) HandleClick(client, s, model, frame);
        if (!s.menu) return;

        auto& menu = *s.menu;
        const auto& preview = model.travelPreview;
        const int cost = model.preferences->paidTravel && !model.config->freeTravel && menu.travelRequest && preview &&
            preview->request == menu.travelRequest && preview->world == s.world->id && preview->error.empty() ? preview->cost : -1;
        const auto label = [&](const Item& item) {
            return item.label + (item.travel && cost >= 0 ? i18n::Format(" ({} Caps)", cost) : std::string());
        };
        const float px = Px(frame);
        const auto& fonts = theme::Fonts();
        const float itemSize = 19.0F * fusionui::kit::TextScale(), titleSize = 22.0F * fusionui::kit::TextScale();
        const ImVec2 itemPad{14 * px, 10 * px};
        const float titleWrap = 260 * px - 24 * px;

        float width = 210 * px - 12 * px;
        for (const auto& item : menu.items)
            width = std::max(width, fonts.regular->CalcTextSizeA(itemSize, FLT_MAX, 0, label(item).c_str()).x + itemPad.x * 2);
        if (!menu.title.empty())
            width = std::max(width, std::min(titleWrap, fonts.bold->CalcTextSizeA(titleSize, FLT_MAX, titleWrap, menu.title.c_str()).x) + 24 * px);

        // Last frame's size: a new auto-sized window stays hidden for its first frame.
        const ImVec2 size = ImGui::FindWindowByName("##ctxmenu") ? ImGui::FindWindowByName("##ctxmenu")->Size : ImVec2{};
        float left = menu.x + 8, top = menu.y + 8;
        if (left + size.x > frame.width - 6) left = menu.x - size.x - 8;
        if (top + size.y > frame.height - 6) top = menu.y - size.y - 8;
        left = std::max(6.0F, std::min(left, frame.width - size.x - 6));
        top = std::max(6.0F, std::min(top, frame.height - size.y - 6));

        ImGui::SetNextWindowPos({left, top});
        if (menu.appearing) ImGui::SetNextWindowFocus();
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::WindowFill());
        ImGui::PushStyleColor(ImGuiCol_Border, theme::Edge());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {6 * px, 6 * px});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 3 * px});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, itemPad);
        ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {0, 0.5F});
        bool close = false;
        std::function<void()> chosen;
        if (ImGui::Begin("##ctxmenu", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_AlwaysAutoResize)) {
            auto* list = ImGui::GetWindowDrawList();
            const ImVec2 at = ImGui::GetWindowPos();
            if (theme::Fo76()) list->AddRectFilled(at, {at.x + ImGui::GetWindowWidth(), at.y + 3 * px}, fusionui::kit::Accent());
            else theme::Frame();
            if (!menu.title.empty()) {
                ImGui::Dummy({0, 5 * px});
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 12 * px);
                ImGui::PushFont(fonts.bold, titleSize);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + titleWrap);
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent()), "%s", menu.title.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
                const float ruleY = ImGui::GetCursorScreenPos().y + 3 * px;
                list->AddLine({at.x + 6 * px, ruleY}, {at.x + 6 * px + width, ruleY}, fusionui::kit::Accent(1.0F, 46));
                ImGui::Dummy({width, 8 * px});
            }
            ImGui::PushFont(fonts.regular, itemSize);
            for (std::size_t i = 0; i < menu.items.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                const auto text = label(menu.items[i]) + "###action";
                if (theme::Button(text.c_str(), {width, 0}, menu.items[i].enabled)) chosen = menu.items[i].action;
                if (menu.appearing && i == 0 && frame.device == fusionui::Device::Gamepad) {
                    ImGui::SetItemDefaultFocus();
                    ImGui::SetNavCursorVisible(true);
                }
                ImGui::PopID();
            }
            ImGui::PopFont();
            // Click outside closes it; the canvas ignores that press, so the next map click opens a new one.
            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
                close = true;
        }
        ImGui::End();
        ImGui::PopStyleVar(6);
        ImGui::PopStyleColor(2);
        menu.appearing = false;
        if (chosen) {
            s.menu.reset();
            chosen();  // may open a new menu (cluster / chooser)
        } else if (close) {
            s.menu.reset();
        }
    }
}
