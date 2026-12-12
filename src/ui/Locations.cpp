#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "map/view/LocationList.h"
#include "map/view/TravelText.h"
#include "ui/MapClient.h"
#include "ui/Panels.h"
#include "ui/Theme.h"
#include "ui/UiText.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr const char* kStar = "\xE2\x98\x85";

        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }
        ImU32 Col(view::Rgb c) { return IM_COL32(c.r, c.g, c.b, 255); }

        float RowHeight(float px) { return Text(20) * 1.2F + Text(15) * 1.2F + 22 * px; }

        bool LocationRow(MapClient& client, const UiState& s, const view::Marker& m, const std::string& detail,
                         const view::Palette& palette, bool& toggleStar, float px) {
            const auto& fonts = theme::Fonts();
            const float height = RowHeight(px), icon = 28 * px, pad = 8 * px, gap = 12 * px;
            const float star = m.favoriteKey.empty() ? 0 : 40 * px;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const ImVec2 max{at.x + ImGui::GetContentRegionAvail().x - star, at.y + height};
            const bool pressed = ImGui::InvisibleButton("##row", {max.x - at.x, height}, ImGuiButtonFlags_EnableNav);
            const bool hot = ImGui::IsItemHovered() || fusionui::kit::ItemNavFocused();
            auto* list = ImGui::GetWindowDrawList();
            if (hot) theme::RowHover(list, at, max);
            list->AddLine({at.x, max.y - 1}, {max.x + star, max.y - 1}, theme::Edge());
            const auto tint = [hot](view::Rgb c) { return theme::RowInk(hot, Col(c)); };
            client.DrawMarkerIcon(list, m.sym, {at.x + pad + icon / 2, (at.y + max.y) / 2}, icon,
                                  {tint(palette.shadow), tint(palette.dim), tint(palette.mid), tint(palette.bright)});
            const float textX = at.x + pad + icon + gap, textY = at.y + 10 * px;
            const ImVec4 clip{textX, at.y, max.x - pad, max.y};
            list->AddText(fonts.regular, Text(20), {textX, textY}, theme::RowInk(hot, theme::Ink()), m.name.c_str(), nullptr, 0, &clip);
            list->AddText(fonts.regular, Text(15), {textX, textY + Text(20) * 1.2F + 2 * px}, theme::RowInk(hot, theme::Secondary()),
                          detail.c_str(), nullptr, 0, &clip);
            if (star > 0) {
                ImGui::SameLine(0, 0);
                const ImVec2 starAt = ImGui::GetCursorScreenPos();
                toggleStar = ImGui::InvisibleButton("##star", {star, height}, ImGuiButtonFlags_EnableNav);
                const bool favorite = IsFavorite(s, m), starHot = ImGui::IsItemHovered() || fusionui::kit::ItemNavFocused();
                if (starHot) {
                    theme::RowHover(list, starAt, {starAt.x + star, starAt.y + height});
                    ImGui::SetItemTooltip("%s", (favorite ? i18n::Text("Remove Favorite") : i18n::Text("Add Favorite")).c_str());
                }
                auto* font = fusionui::common::CurrentFonts().regular;
                const ImVec2 size = font->CalcTextSizeA(Text(20), FLT_MAX, 0, kStar);
                list->AddText(font, Text(20), {starAt.x + (star - size.x) / 2, starAt.y + (height - size.y) / 2},
                              favorite ? theme::RowInk(starHot, fusionui::kit::Accent()) : theme::Disabled, kStar);
            }
            return pressed;
        }
    }

    void ToggleLocations(UiState& s, bool focus) {
        s.locationList = !s.locationList;
        s.focusLocations = s.locationList && focus;
        if (s.locationList) {
            s.resultsOpen = false;
            s.menu.reset();
            s.pinEdit.reset();
            CloseActivityCard(s);
        }
    }

    void DrawLocations(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (s.locationShow != model.showCount) {
            s.locationShow = model.showCount;
            s.locationList = false;
        }
        // Hidden under another panel, it must not take Back either.
        if (!s.world || s.options || s.resultsOpen || s.pinEdit || model.nuke->active || RespawnActive(model) ||
            DestinationPickActive(model) || ModalOpen(s))
            s.locationList = false;
        if (!s.locationList) return;

        const float px = fusionui::kit::UiScale(), top = s.resultsY + 8 * px;
        const float maxHeight = std::max(200 * px, frame.height - BottomBarHeight() - (client.IsPipboy() ? 72 : 16) * px - top);
        const bool focus = std::exchange(s.focusLocations, false);
        const auto vis = MakeVisibility(s, model);
        const auto vp = ViewportOf(frame);
        std::optional<view::Marker> chosen, starred;
        if (panel::Begin("##locationList", {frame.width - 40 * px, top}, {1, 0},
                         std::min(440 * px * static_cast<float>(model.preferences->textScale), frame.width - 80 * px), maxHeight, px)) {
            panel::Heading(i18n::Text("LOCATIONS").c_str());
            if (panel::Button(i18n::Text("All places").c_str(), !s.locationFavorites, px)) s.locationFavorites = false;
            if (focus) {
                ImGui::FocusItem();
                ImGui::SetNavCursorVisible(true);
            }
            ImGui::SameLine(0, 8 * px);
            if (panel::Button(i18n::Text("Favorites").c_str(), s.locationFavorites, px)) s.locationFavorites = true;
            if (panel::Button(((s.locationNearest ? i18n::Text("Sort: Nearest") : i18n::Text("Sort: Name")) + "###locationSort").c_str(), false, px))
                s.locationNearest = !s.locationNearest;
            const auto rows = view::LocationRows(s.markers, vis, s.locationNearest,
                                                 [&](const view::Marker& m) { return !s.locationFavorites || IsFavorite(s, m); });
            if (rows.empty()) {
                panel::Note((s.locationFavorites ? i18n::Text("No favorites on this map. Select a star to add one.")
                                                 : i18n::Text("No known places on this map.")).c_str());
            } else {
                const float rowHeight = RowHeight(px);
                const float room = std::max(rowHeight, maxHeight - ImGui::GetCursorPosY() - 20 * px);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
                if (ImGui::BeginChild("##locationRows", {0, std::min(room, rowHeight * static_cast<float>(rows.size()))},
                                      ImGuiChildFlags_NavFlattened)) {
                    const auto clock = MakeClock(model);
                    const auto paletteCtx = MakePaletteContext(s, model);
                    ImGuiListClipper clipper;
                    clipper.Begin(static_cast<int>(rows.size()), rowHeight);
                    while (clipper.Step())
                        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                            const auto& m = s.markers[rows[static_cast<std::size_t>(i)]];
                            std::string detail = m.distance ? view::DistanceText(*m.distance) : std::string();
                            if (const auto travel = view::TravelText(m, vis, clock); !travel.empty())
                                detail += (detail.empty() ? "" : " \xC2\xB7 ") + travel;
                            ImGui::PushID(m.id.c_str());
                            bool toggleStar = false;
                            if (LocationRow(client, s, m, detail, view::MarkerPalette(m, vis, paletteCtx), toggleStar, px)) chosen = m;
                            if (toggleStar) starred = m;
                            ImGui::PopID();
                        }
                }
                ImGui::EndChild();
                ImGui::PopStyleVar();
            }
        }
        panel::End();
        if (starred) ToggleFavorite(s, *starred);
        if (chosen) {
            CenterAndPulse(s, *chosen, vp);
            double x = 0, y = 0;
            view::MapToScreen(s.view, chosen->px, chosen->py, x, y);
            OpenLocationMenu(s, model, *chosen, static_cast<float>(x), static_cast<float>(y), vp);
        }
    }
}
