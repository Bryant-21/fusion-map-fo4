#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "map/view/MarkerIconKey.h"
#include "map/view/Palette.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Panels.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace fo76mm::ui {
    namespace {
        constexpr const char* kPinIcon = "fo4_PlayerSet";

        ImU32 Col(view::Rgb c, float alpha = 1.0F) {
            return IM_COL32(c.r, c.g, c.b, static_cast<int>(std::clamp(alpha, 0.0F, 1.0F) * 255.0F));
        }

        ImVec2 Screen(const view::View& v, double px, double py) {
            double x = 0, y = 0;
            view::MapToScreen(v, px, py, x, y);
            return {static_cast<float>(x), static_cast<float>(y)};
        }

        float HitRadius(const UiState& s, const fusionui::FrameContext& frame) {
            return CurrentMarkerSize(s, ViewportOf(frame)) * 0.65F + 6;
        }

        bool PinAt(const UiState& s, float x, float y, float radius) {
            if (!s.pickPin) return false;
            const ImVec2 c = Screen(s.view, s.pickPin->px, s.pickPin->py);
            return (c.x - x) * (c.x - x) + (c.y - y) * (c.y - y) <= radius * radius;
        }

        // Location markers carry their reference's FormID in hex; quest, pin, dynamic and route markers do not.
        bool LocationId(std::string_view id) {
            return !id.empty() && id.size() <= 8 && std::ranges::all_of(id, [](unsigned char c) { return std::isxdigit(c) != 0; });
        }

        const view::Marker* LocationAt(const MapClient& client, const UiState& s, const MapState& model, float x, float y,
                                       const fusionui::FrameContext& frame) {
            const auto vp = ViewportOf(frame);
            const auto hit = view::MarkerAt(s.drawn, MakeVisibility(s, model), s.view, x, y, CurrentMarkerSize(s, vp),
                                            view::ActorScreenSize(vp.height), [&client](std::string_view sym) { return client.MarkerKey(sym); });
            if (!hit) return nullptr;
            const auto& m = s.drawn[*hit];
            return m.kind == view::MarkerKind::Location && !m.name.empty() && LocationId(m.id) && ValidMapPoint(s, m.px, m.py) ? &m : nullptr;
        }

        void Confirm(UiState& s) {
            if (!s.pickPin || std::exchange(s.pickSent, true)) return;
            nlohmann::json request{{"op", "confirm"}, {"world", s.pickPin->world}, {"px", s.pickPin->px}, {"py", s.pickPin->py}};
            if (!s.pickPin->marker.empty()) request["marker"] = s.pickPin->marker;
            Native("fullScreenMapDestination", request.dump());
        }

        void Sync(UiState& s, const MapState& model) {
            if (s.pickPin && (!s.world || s.pickPin->world != s.world->id)) {
                s.pickPin.reset();
                s.pickSent = false;
            }
            if (model.destinationPick == s.pickSeen) return;
            s.pickSeen = model.destinationPick;
            s.pickPin.reset();
            s.pickSent = false;
            if (!model.destinationPick->active) return;
            CloseGallery(s);
            CloseMissions(s);
            CloseActivityCard(s);
            s.travel.reset();
            s.menu.reset();
            s.pinEdit.reset();
            s.click.reset();
            s.options = s.activityPanel = s.pinList = s.resultsOpen = false;
        }

        void HandleClick(const MapClient& client, UiState& s, const MapState& model, const fusionui::FrameContext& frame) {
            const auto click = *s.click;
            s.click.reset();
            if (s.pickSent) return;
            if (click.twice && PinAt(s, click.x, click.y, HitRadius(s, frame))) {
                Confirm(s);
                return;
            }
            UiState::PickPin pin{s.world->id};
            if (const auto* m = LocationAt(client, s, model, click.x, click.y, frame)) {
                pin.px = m->px;
                pin.py = m->py;
                pin.marker = m->id;
                pin.name = m->name;
            } else {
                view::ScreenToMap(s.view, click.x, click.y, pin.px, pin.py);
                if (!ValidMapPoint(s, pin.px, pin.py)) {
                    ShowNotice(s, i18n::Text("Choose a destination inside the map."));
                    return;
                }
            }
            s.pickPin = std::move(pin);
            s.focusPickConfirm = frame.device == fusionui::Device::Gamepad;
        }

        void DrawPin(const MapClient& client, ImDrawList* list, const UiState& s, const MapState& model, float size) {
            if (!s.pickPin) return;
            const ImVec2 c = Screen(s.view, s.pickPin->px, s.pickPin->py);
            const auto palette = view::QuestPaletteFor(model.preferences->colorblindPalette);
            const auto pulse = static_cast<float>(0.5 + 0.5 * std::sin(ImGui::GetTime() * 4));
            list->AddCircle(c, size * (0.7F + 0.15F * pulse), Col(palette.shadow, 0.6F), 0, 6 * fusionui::kit::UiScale());
            list->AddCircle(c, size * (0.7F + 0.15F * pulse), Col(palette.bright), 0, 3 * fusionui::kit::UiScale());
            const ImVec2 icon{c.x, view::IconCenterY(client.MarkerKey(kPinIcon), c.y, size)};
            if (!client.DrawMarkerIcon(list, kPinIcon, icon, size, {Col(palette.shadow), Col(palette.dim), Col(palette.mid), Col(palette.bright)}))
                list->AddCircleFilled(c, size * 0.25F, Col(palette.bright));
        }
    }

    void DrawRoutes(ImDrawList* list, const UiState& s, const MapState& model, const view::Palette& palette, float markerSize) {
        const auto& live = *model.liveMarkers;
        if (live.world != s.world->id || model.nuke->active) return;
        const float scale = fusionui::kit::UiScale();
        for (const auto& route : live.routes) {
            const ImVec2 a = Screen(s.view, route.ax, route.ay), b = Screen(s.view, route.bx, route.by);
            const float dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
            const float gap = markerSize * 0.5F;
            if (length <= gap + 24 * scale) continue;
            const ImVec2 dir{dx / length, dy / length};
            const ImVec2 tip{b.x - dir.x * gap, b.y - dir.y * gap};
            list->AddLine(a, tip, IM_COL32(12, 16, 18, 210), 6 * scale);
            list->AddLine(a, tip, Col(palette.bright, 0.9F), 3 * scale);
            DrawEdgeArrow(list, {tip.x - dir.x * 13 * scale, tip.y - dir.y * 13 * scale}, std::atan2(dir.y, dir.x), Col(palette.bright), scale);
        }
    }

    bool DestinationPickActive(const MapState& model) { return model.destinationPick->active; }

    void CancelDestinationPick() { Native("fullScreenMapDestination", R"({"op":"cancel"})"); }

    void DrawDestinationPick(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        Sync(s, model);
        if (!s.world || !model.destinationPick->active) return;
        const auto& pick = *model.destinationPick;
        if (s.click) HandleClick(client, s, model, frame);
        if (s.pickPin && !ImGui::GetIO().WantTextInput && !GImGui->NavCursorVisible &&
            (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
            Confirm(s);

        ImGui::Begin("##canvas");
        DrawPin(client, ImGui::GetWindowDrawList(), s, model, CurrentMarkerSize(s, ViewportOf(frame)));
        ImGui::End();

        const float px = fusionui::kit::UiScale();
        if (panel::Begin("##destinationPick", {frame.width - 40 * px, 28 * px}, {1, 0}, 400 * px, frame.height - 160 * px, px)) {
            panel::Heading(pick.title.c_str());
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted((pick.label.empty() ? i18n::Text("Choose a destination") : i18n::Format("Choose a destination for {}", pick.label)).c_str());
            ImGui::PopTextWrapPos();
            if (s.pickPin && !s.pickPin->name.empty()) panel::SubHeading(s.pickPin->name.c_str());
            else panel::Note((s.pickPin ? i18n::Text("Destination marked. Confirm it, or pick again.") : i18n::Text("Pick a point or a location on the map.")).c_str());
            ImGui::Dummy({0, 8 * px});
            const float full = ImGui::GetContentRegionAvail().x;
            const bool ready = s.pickPin && !s.pickSent;
            if (panel::Button(i18n::Text("Confirm").c_str(), ready, px, ready, 0, full)) Confirm(s);
            if (std::exchange(s.focusPickConfirm, false)) {
                ImGui::FocusItem();
                ImGui::SetNavCursorVisible(true);  // so A / Enter confirm
            }
            ImGui::Dummy({0, 2 * px});
            if (panel::Button(i18n::Text("Cancel").c_str(), false, px, true, 0, full)) CancelDestinationPick();
        }
        panel::End();
    }
}
