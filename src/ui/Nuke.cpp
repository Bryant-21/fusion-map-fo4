#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Panels.h"
#include "ui/Theme.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>

namespace fo76mm::ui {
    namespace {
        namespace theme = fusionui::kit::theme;
        constexpr ImU32 kZoneFill = IM_COL32(205, 58, 64, 107);
        constexpr ImU32 kAimFill = IM_COL32(205, 58, 64, 140);
        constexpr ImU32 kLabelFill = IM_COL32(20, 23, 24, 230);
        constexpr ImU32 kExclusionEdge = IM_COL32(0xF6, 0x72, 0x59, 0xFF);
        constexpr ImU32 kExclusionShade = IM_COL32(24, 28, 29, 92);
        constexpr ImU32 kHatch = IM_COL32(246, 114, 89, 153);
        constexpr ImU32 kCrosshair = IM_COL32(0xFF, 0xDD, 0xD8, 0xFF);

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }

        ImVec2 Screen(const view::View& v, double px, double py) {
            double x = 0, y = 0;
            view::MapToScreen(v, px, py, x, y);
            return {static_cast<float>(x), static_cast<float>(y)};
        }

        bool Excluded(const MapState& model, double px, double py) {
            return std::ranges::any_of(model.overlays->exclusions, [&](const auto& polygon) { return view::PointInPolygon(polygon, px, py); });
        }

        // 45° hatching clipped to the polygon: every line x - y = c is cut where it crosses the edges.
        void Hatch(ImDrawList* list, const std::vector<ImVec2>& polygon, float width, float height, float spacing, float thickness) {
            std::vector<float> ys;
            for (float c = -height; c < width; c += spacing) {
                ys.clear();
                for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
                    const ImVec2 a = polygon[j], b = polygon[i];
                    const float da = a.x - a.y - c, db = b.x - b.y - c;
                    if ((da > 0) != (db > 0)) ys.push_back(a.y + da / (da - db) * (b.y - a.y));
                }
                std::ranges::sort(ys);
                for (std::size_t k = 0; k + 1 < ys.size(); k += 2)
                    list->AddLine({c + ys[k], ys[k]}, {c + ys[k + 1], ys[k + 1]}, kHatch, thickness);
            }
        }

        // The map point under the pointer (the controller cursor moves the pointer too).
        std::optional<std::pair<double, double>> PointerTarget(const UiState& s) {
            if (!ImGui::IsMousePosValid()) return std::nullopt;
            const auto& mouse = ImGui::GetIO().MousePos;
            double px = 0, py = 0;
            view::ScreenToMap(s.view, mouse.x, mouse.y, px, py);
            if (!ValidMapPoint(s, px, py)) return std::nullopt;
            return std::pair{px, py};
        }
    }

    void SyncNuke(UiState& s, const MapState& model) {
        if (s.nukeTargeting != model.nuke->active) {
            s.nukeTargeting = model.nuke->active;
            s.nukeCandidate.reset();
            s.dragging = false;
            // Targeting hides these panels, so close them and Back never hits one unseen.
            s.menu.reset();
            if (s.nukeTargeting) {
                s.options = s.pinList = s.resultsOpen = false;
                s.pinEdit.reset();
                CloseMissions(s);
                CloseGallery(s);
            }
        }
        if (s.overlaysSeen != model.overlays) {
            s.overlaysSeen = model.overlays;
            if (s.nukeCandidate && Excluded(model, s.nukeCandidate->first, s.nukeCandidate->second)) BackToNukeAim(s);
        }
    }

    void DrawNukeIcon(MapClient& client, ImDrawList* list, ImVec2 center, float size, bool inbound) {
        const auto* texture = client.MapTexture(inbound ? "missions/nuke-inbound.dds" : "missions/nuke-zone.dds", false);
        if (texture && texture->width > 0 && texture->height > 0) {
            const float scale = size / std::max(texture->width, texture->height);
            const float w = texture->width * scale / 2, h = texture->height * scale / 2;
            list->AddImage(texture->Id(), {center.x - w, center.y - h}, {center.x + w, center.y + h});
        } else {
            const auto palette = view::PaletteFromColor({255, 224, 130});
            const auto col = [](view::Rgb c) { return IM_COL32(c.r, c.g, c.b, 255); };
            fusionui::icons::Draw(list, "fo4_RadioactiveArea", center, size,
                               {col(palette.shadow), col(palette.dim), col(palette.mid), col(palette.bright)});
        }
    }

    void DrawZones(MapClient& client, ImDrawList* list, const UiState& s, const MapState& model, const fusionui::FrameContext& f) {
        const float px = Px(f);
        const auto& v = s.view;
        if (MakeVisibility(s, model).layers.zones) {
            auto* bold = fo76mm::ui::theme::Fonts().bold;
            const float size = 16 * px;
            for (const auto& zone : model.overlays->zones) {
                const ImVec2 c = Screen(v, zone.px, zone.py);
                const ImVec2 radius{std::max(1.0F, static_cast<float>(zone.rx * v.s)), std::max(1.0F, static_cast<float>(zone.ry * v.s))};
                list->AddEllipseFilled(c, radius, kZoneFill);
                list->AddEllipse(c, radius, fusionui::kit::Accent(), 0, 0, 2 * px);
                DrawNukeIcon(client, list, c, 48 * px, zone.inbound);
                const auto label = view::ZoneLabel(zone.label, zone.remaining, zone.inbound);
                const ImVec2 text = bold->CalcTextSizeA(size, FLT_MAX, 0, label.c_str());
                const float width = text.x + 20 * px, y = c.y + 40 * px;
                list->AddRectFilled({c.x - width / 2, y - 15 * px}, {c.x + width / 2, y + 15 * px}, ui::theme::Fill(kLabelFill));
                list->AddText(bold, size, {c.x - text.x / 2, y - text.y / 2}, fusionui::kit::Accent(), label.c_str());
            }
        }
        if (!model.nuke->active) return;
        std::vector<ImVec2> points;
        for (const auto& polygon : model.overlays->exclusions) {
            points.clear();
            for (const auto& [x, y] : polygon) points.push_back(Screen(v, x, y));
            list->AddConcavePolyFilled(points.data(), static_cast<int>(points.size()), kExclusionShade);
            Hatch(list, points, f.width, f.height, 16 * px, px);
            list->AddPolyline(points.data(), static_cast<int>(points.size()), kExclusionEdge, ImDrawFlags_Closed, 2 * px);
        }
    }

    void DrawNukeAim(ImDrawList* list, const UiState& s, const MapState& model, const fusionui::FrameContext& f) {
        if (!model.nuke->active) return;
        const auto aim = s.nukeCandidate ? s.nukeCandidate : PointerTarget(s);
        if (!aim) return;
        const float px = Px(f);
        const ImVec2 c = Screen(s.view, aim->first, aim->second);
        const ImVec2 radius{std::max(1.0F, static_cast<float>(model.nuke->radiusPx * s.view.s)),
                            std::max(1.0F, static_cast<float>(model.nuke->radiusPxY * s.view.s))};
        list->AddEllipseFilled(c, radius, kAimFill);
        list->AddEllipse(c, radius, fusionui::kit::Accent(), 0, 0, 2 * px);
        list->AddRectFilled({c.x - px, c.y - 14 * px}, {c.x + px, c.y + 14 * px}, kCrosshair);
        list->AddRectFilled({c.x - 14 * px, c.y - px}, {c.x + 14 * px, c.y + px}, kCrosshair);
    }

    void ChooseNukeTarget(UiState& s, const MapState& model, double px, double py) {
        if (s.nukeCandidate) return;
        if (!ValidMapPoint(s, px, py)) {
            ShowNotice(s, i18n::Text("Choose a target inside the map."));
            return;
        }
        if (Excluded(model, px, py)) {
            ShowNotice(s, i18n::Text("This target is in an excluded area."));
            return;
        }
        s.nukeCandidate = std::pair{px, py};
        s.dragging = false;
        s.notice.clear();
        s.focusNukeConfirm = true;
    }

    void BackToNukeAim(UiState& s) {
        s.nukeCandidate.reset();
        s.dragging = false;
        ImGui::SetWindowFocus(nullptr);
    }

    void DrawNuke(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (!s.world || !model.nuke->active || !s.nukeCandidate) return;
        const float px = Px(frame);
        const float width = 360 * px;
        const auto* last = ImGui::FindWindowByName("##nukeConfirm");
        const float height = last ? last->Size.y : 220 * px;
        const ImVec2 target = Screen(s.view, s.nukeCandidate->first, s.nukeCandidate->second);
        const ImVec2 pos{std::max(12 * px, std::min(frame.width - width - 12 * px, target.x + 24 * px)),
                         std::max(80 * px, std::min(frame.height - height - 80 * px, target.y + 24 * px))};
        if (panel::Begin("##nukeConfirm", pos, {0, 0}, width, frame.height - 160 * px, px)) {
            const auto& fonts = fo76mm::ui::theme::Fonts();
            ImGui::PushFont(fonts.regular, Text(24));
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent()), "%s", i18n::Text("SELECT STRIKE TARGET").c_str());
            ImGui::PopFont();
            ImGui::PushFont(fonts.regular, Text(20));
            ImGui::PushTextWrapPos(0);
            ImGui::TextUnformatted(i18n::Text("Send this target to the launch system?").c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
            ImGui::Dummy({0, 8 * px});
            const float full = ImGui::GetContentRegionAvail().x;
            if (panel::Button(i18n::Text("Choose another target").c_str(), false, px, true, 0, full)) BackToNukeAim(s);
            ImGui::Dummy({0, 2 * px});
            if (panel::Button(i18n::Text("Confirm target").c_str(), true, px, true, 0, full))
                Native("fullScreenMapNukeTargetConfirm",
                       nlohmann::json{{"px", s.nukeCandidate->first}, {"py", s.nukeCandidate->second}}.dump());
            if (std::exchange(s.focusNukeConfirm, false)) {
                ImGui::FocusItem();
                ImGui::SetNavCursorVisible(true);  // Enter / A confirm
            }
        }
        panel::End();
    }
}
