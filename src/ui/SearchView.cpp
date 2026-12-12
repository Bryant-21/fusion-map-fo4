#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "map/MarkerList.h"
#include "ui/MapClient.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <unordered_set>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        ImU32 RowHot() { return fusionui::kit::Accent(1.0F, 46); }
        constexpr ImU32 kActorOutline = IM_COL32(0x18, 0x1C, 0x1D, 0xFF);

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }

        ImU32 Col(view::Rgb c) { return IM_COL32(c.r, c.g, c.b, 255); }

        std::vector<const view::Activity*> SearchActivities(const UiState& s, const MapState& model,
                                                            const std::vector<RegionWorkshop>& workshops) {
            std::vector<const view::Activity*> acts;
            if (model.activities->world == s.world->id) {
                const bool events = EventsAvailable(*s.world);
                for (const auto& entry : model.activities->entries)
                    if (events || entry.base.kind != "event") acts.push_back(&entry.base);
            }
            for (const auto& w : workshops) acts.push_back(&w.entry);
            return acts;
        }

        std::vector<view::SearchEntry> SearchableEntries(const UiState& s, const MapState& model,
                                                         const std::vector<RegionWorkshop>& workshops,
                                                         const std::vector<const view::Activity*>& acts) {
            const auto vis = MakeVisibility(s, model);
            const auto indexOf = [&acts](const std::string& id) -> std::optional<std::size_t> {
                const auto it = std::find_if(acts.begin(), acts.end(), [&](const view::Activity* a) { return a->id == id; });
                return it == acts.end() ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(it - acts.begin()));
            };
            std::unordered_set<std::string> linked;
            std::vector<view::SearchEntry> entries;
            for (std::size_t i = 0; i < s.markers.size(); ++i) {
                const auto& marker = s.markers[i];
                if (!view::IsShown(marker, vis)) continue;
                std::optional<std::size_t> activityIndex;
                if (!marker.activity.empty()) activityIndex = indexOf(marker.activity);
                else if (const auto* workshop = WorkshopForMarker(marker, workshops)) activityIndex = indexOf(workshop->entry.id);
                if (marker.workshop && !activityIndex) continue;
                if (activityIndex) linked.insert(acts[*activityIndex]->id);
                entries.push_back(view::MakeEntry(&marker, i, activityIndex ? acts[*activityIndex] : nullptr, activityIndex));
            }
            for (std::size_t i = 0; i < acts.size(); ++i) {
                const auto& a = *acts[i];
                if (linked.contains(a.id) || (a.kind == "quest" && !vis.layers.quests) ||
                    (a.kind == "event" && !vis.layers.events) ||
                    (a.kind == "workshop" && (!vis.layers.locations || !(vis.locationCategories & view::LocationCategoryBit("settlements")))))
                    continue;
                entries.push_back(view::MakeEntry(nullptr, std::nullopt, &a, i));
            }
            return entries;
        }

        void Pick(UiState& s, const MapState& model, const view::SearchEntry& entry, const std::vector<const view::Activity*>& acts,
                  view::Viewport vp) {
            s.searchMode.clear();
            s.resultsOpen = false;
            const auto length = std::min(entry.name.size(), sizeof(s.search) - 1);
            entry.name.copy(s.search, length);
            s.search[length] = '\0';
            ImGui::SetWindowFocus(nullptr);
            s.menu.reset();
            const view::Marker* marker = entry.marker ? &s.markers[*entry.marker] : nullptr;
            const view::Activity* activity = entry.activity ? acts[*entry.activity] : nullptr;
            if (activity) OpenActivity(s, model, activity->id, marker ? marker->id : std::string(), std::nullopt, vp);
            if (marker && marker->kind == view::MarkerKind::Pin)
                OpenPinEditor(s, marker->px, marker->py, marker->name, PinIdOf(*marker), marker->pinCategory);
            const double px = marker ? marker->px : activity->px, py = marker ? marker->py : activity->py;
            if ((marker || activity->hasPoint) && ValidMapPoint(s, px, py)) {
                view::CenterOn(s.view, px, py, vp, s.world->mapW, s.world->mapH);
                s.pulse = UiState::Pulse{px, py, Clock::now()};
            }
        }

        bool ResultRow(MapClient& client, const UiState& s, const view::SearchEntry& entry, const view::Marker* marker,
                       view::Palette palette, bool highlighted, float px) {
            const auto& fonts = theme::Fonts();
            const float nameSize = Text(18), hintSize = Text(13), icon = 16 * px, padX = 10 * px, gap = 8 * px;
            const float textHeight = nameSize * 1.2F + 3 * px + hintSize * 1.2F;
            const ImVec2 size{ImGui::GetContentRegionAvail().x, std::max(56 * px, textHeight + 12 * px)};
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = ImGui::InvisibleButton("##row", size, ImGuiButtonFlags_EnableNav);
            auto* list = ImGui::GetWindowDrawList();
            const ImVec2 max{at.x + size.x, at.y + size.y};
            if (highlighted || ImGui::IsItemHovered() || fusionui::kit::ItemNavFocused()) {
                list->AddRectFilled(at, max, RowHot());
                list->AddRect({at.x + 1, at.y + 1}, {max.x - 1, max.y - 1}, fusionui::kit::Accent());
            }
            list->AddLine({at.x, max.y - 1}, {max.x, max.y - 1}, theme::Edge());

            const float midY = at.y + size.y / 2;
            if (marker && marker->kind == view::MarkerKind::Actor) {
                const float half = 5 * px;
                const ImVec2 c{at.x + padX + icon / 2, midY};
                list->AddRectFilled({c.x - half, c.y - half}, {c.x + half, c.y + half}, Col(palette.bright));
                list->AddRect({c.x - half - 1, c.y - half - 1}, {c.x + half + 1, c.y + half + 1}, kActorOutline);
            } else if (!DrawBuiltinIcon(list, entry.sym, {at.x + padX + icon / 2, midY}, icon, 1.0F,
                                       client.Model().preferences->colorblindPalette)) {
                client.DrawMarkerIcon(list, entry.sym, {at.x + padX + icon / 2, midY}, icon,
                                      {Col(palette.shadow), Col(palette.dim), Col(palette.mid), Col(palette.bright)});
            }
            float right = max.x - padX;
            if (marker && IsFavorite(s, *marker)) {
                const float starSize = Text(14);
                const float starWidth = fonts.regular->CalcTextSizeA(starSize, FLT_MAX, 0, "\xE2\x98\x85").x;
                right -= starWidth;
                list->AddText(fonts.regular, starSize, {right, midY - starSize * 0.6F}, fusionui::kit::Accent(), "\xE2\x98\x85");
                right -= gap;
            }
            const float textX = at.x + padX + icon + gap;
            const float textY = midY - textHeight / 2;
            const ImVec4 clip{textX, at.y, right, max.y};
            list->AddText(fonts.regular, nameSize, {textX, textY}, Col(palette.bright), entry.name.c_str(), nullptr, 0, &clip);
            list->AddText(fonts.regular, hintSize, {textX, textY + nameSize * 1.2F + 3 * px}, theme::Ink(), entry.hint.c_str(),
                          nullptr, 0, &clip);
            return pressed;
        }
    }

    std::vector<RegionWorkshop> RegionWorkshops(const UiState& s, const MapState& model) {
        std::vector<RegionWorkshop> out;
        if (!s.world) return out;
        const auto vis = MakeVisibility(s, model);
        const auto byId = [&s](const std::string& id) -> const view::Marker* {
            const auto it = std::find_if(s.markers.begin(), s.markers.end(), [&](const view::Marker& m) {
                return m.kind != view::MarkerKind::Pin && m.id == id;
            });
            return it == s.markers.end() ? nullptr : &*it;
        };
        std::unordered_set<std::string> linked;
        // setActivities replaces the region's workshop list.
        const bool live = model.activities->sequence != 0 && model.activities->world == s.world->id;
        for (const auto& source : live ? model.activities->workshops : s.world->workshops) {
            RegionWorkshop w;
            w.entry = {source.id, source.name, "workshop", source.sym, {}, false, source.owned.value_or(false), true, source.px, source.py, {}};
            w.markerId = source.markerId;
            w.owned = source.owned;
            w.source = &source;
            const auto* marker = byId(source.markerId);
            if (marker) {
                linked.insert(marker->id);
                w.entry.sym = marker->sym;
                if (view::HasDiscoveredTravel(*marker, vis)) w.travelMin = marker->travelMin;
            }
            w.discovered = source.discovered || (marker && view::HasDiscoveredTravel(*marker, vis));
            out.push_back(std::move(w));
        }
        for (const auto& marker : s.markers) {
            if (!marker.workshop || marker.kind == view::MarkerKind::Pin || linked.contains(marker.id) ||
                !ValidMapPoint(s, marker.px, marker.py))
                continue;
            RegionWorkshop w;
            w.entry = {"workshopMarker" + marker.id, marker.name, "workshop", marker.sym, {}, false, false, true, marker.px, marker.py, {}};
            w.discovered = view::HasDiscoveredTravel(marker, vis);
            if (w.discovered) w.travelMin = marker.travelMin;
            out.push_back(std::move(w));
        }
        for (auto& w : out)
            if (w.entry.sym.empty()) w.entry.sym = "fo4_Settlement";
        const bool debugAll = model.config->debug && model.config->showAll;
        std::erase_if(out, [debugAll](const RegionWorkshop& w) { return !w.entry.owned && !w.discovered && !debugAll; });
        return out;
    }

    const RegionWorkshop* WorkshopForMarker(const view::Marker& m, const std::vector<RegionWorkshop>& workshops) {
        const auto it = std::find_if(workshops.begin(), workshops.end(), [&m](const RegionWorkshop& w) {
            return w.markerId == m.id || w.entry.id == "workshopMarker" + m.id;
        });
        return it == workshops.end() ? nullptr : &*it;
    }

    void DrawSearch(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        const bool pick = std::exchange(s.pickResult, false);
        const int step = std::exchange(s.resultStep, 0);
        if (!s.world || !s.resultsOpen || model.nuke->active) {
            s.resultCursor = -1;
            return;
        }

        const auto vis = MakeVisibility(s, model);
        const auto workshops = vis.layers.locations ? RegionWorkshops(s, model) : std::vector<RegionWorkshop>{};
        const auto acts = SearchActivities(s, model, workshops);
        std::vector<view::SearchEntry> hits;
        std::string query(s.search);
        query.erase(0, query.find_first_not_of(" \t\r\n"));
        query.erase(query.find_last_not_of(" \t\r\n") + 1);
        if (!s.searchMode.empty()) {
            for (const auto* m : LocationGroup(s, model, s.searchMode)) {
                if (hits.size() == 40) break;
                hits.push_back(view::MakeEntry(m, static_cast<std::size_t>(m - s.markers.data()), nullptr, std::nullopt));
            }
            if (hits.empty()) s.searchMode.clear();
        } else {
            if (query.empty()) {
                s.resultsOpen = false;
                return;
            }
            hits = view::RankedHits(SearchableEntries(s, model, workshops, acts), query);
        }
        if (query.empty() && hits.empty()) {
            s.resultsOpen = false;
            return;
        }

        const int last = static_cast<int>(hits.size()) - 1;
        s.resultCursor = hits.empty() ? -1 : std::clamp(s.resultCursor + step, step ? 0 : -1, last);
        const auto vp = ViewportOf(frame);
        if (pick && !hits.empty()) {
            Pick(s, model, hits[static_cast<std::size_t>(std::max(s.resultCursor, 0))], acts, vp);
            return;
        }

        const float px = Px(frame);
        const auto paletteCtx = MakePaletteContext(s, model);
        ImGui::SetNextWindowPos({s.resultsX, s.resultsY});
        ImGui::SetNextWindowSizeConstraints({380 * px, 0}, {380 * px, 400 * px});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::WindowFill());
        ImGui::PushStyleColor(ImGuiCol_Border, theme::Edge());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 0});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        const view::SearchEntry* picked = nullptr;
        if (ImGui::Begin("##results", nullptr,
                         ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing)) {
            theme::Frame();
            for (std::size_t i = 0; i < hits.size(); ++i) {
                const auto& entry = hits[i];
                const view::Marker* marker = entry.marker ? &s.markers[*entry.marker] : nullptr;
                const auto palette = marker ? view::MarkerPalette(*marker, vis, paletteCtx) : view::QuestPaletteFor(paletteCtx.colorblindPalette);
                ImGui::PushID(static_cast<int>(i));
                const bool highlighted = static_cast<int>(i) == s.resultCursor;
                if (ResultRow(client, s, entry, marker, palette, highlighted, px)) picked = &entry;
                if (highlighted && step) ImGui::SetScrollHereY();
                ImGui::PopID();
            }
            if (hits.empty()) {
                ImGui::PushFont(theme::Fonts().regular, Text(18));
                ImGui::SetCursorPos({10 * px, 22 * px});
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Secondary()), "%s", i18n::Text("Nothing found.").c_str());
                ImGui::Dummy({0, 22 * px});
                ImGui::PopFont();
            }
        }
        ImGui::End();
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(2);
        if (picked) Pick(s, model, *picked, acts, vp);
    }
}
