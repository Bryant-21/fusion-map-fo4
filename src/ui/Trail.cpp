#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Theme.h"
#include "ui/Views.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Panels.h"
#include "ui/UiText.h"
#include "fusionui/Kit.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <format>
#include <nlohmann/json.hpp>

namespace fo76mm::ui {
    namespace {
        void UpdateDates(UiState& s) {
            if (s.trailSelection.empty()) return;
            std::snprintf(s.trailFromDate, sizeof(s.trailFromDate), "%s", view::TrailDate(s.trailSelection[s.trailFrom].timestamp).c_str());
            std::snprintf(s.trailToDate, sizeof(s.trailToDate), "%s", view::TrailDate(s.trailSelection[s.trailTo].timestamp).c_str());
            s.trailDateError = false;
        }

        void SelectRange(UiState& s, int from, int to) {
            s.trailFrom = from;
            s.trailTo = to;
            s.trailCursor = from;
            s.trailPlaying = s.trailReplay = false;
            s.trailRenderedFrom = -1;
            UpdateDates(s);
        }
    }

    void SyncTrail(UiState& s, const MapState& model) {
        const bool all = model.preferences->trailAllSessions;
        if (s.trailFilterSource != model.trail || s.trailFilterAll != all) {
            s.trailFilterSource = model.trail;
            s.trailFilterAll = all;
            s.trailSelection = s.world && model.trail->world == s.world->id
                ? view::TrailSelection(model.trail->points, model.trail->currentSession, all) : std::vector<trail::Point>{};
            SelectRange(s, 0, std::max(0, static_cast<int>(s.trailSelection.size()) - 1));
        }
        if (!s.trailPanel || !model.preferences->showTrail || model.nuke->active || s.galleryOpen) {
            s.trailPlaying = s.trailReplay = false;
            if (!s.trailPanel && !s.trailSelection.empty() &&
                (s.trailFrom != 0 || s.trailTo != static_cast<int>(s.trailSelection.size()) - 1))
                SelectRange(s, 0, static_cast<int>(s.trailSelection.size()) - 1);
        }
        if (s.trailPlaying && !s.trailSelection.empty()) {
            s.trailCursor = view::AdvanceTrail(s.trailSelection, s.trailCursor,
                                              std::min(0.25F, ImGui::GetIO().DeltaTime) * s.trailSpeed,
                                              static_cast<std::size_t>(s.trailTo));
            if (s.trailCursor >= s.trailTo) s.trailPlaying = false;
        }
    }

    void DrawTrailLine(ImDrawList* list, const std::vector<view::TrailStrip>& strips, view::Rgb color, float scale) {
        // Every outline first: one drawn later would cut across the lines it meets.
        for (const auto [ink, width] : {std::pair{IM_COL32(12, 16, 18, 110), 4.0F}, std::pair{IM_COL32(color.r, color.g, color.b, 150), 2.0F}})
            for (const auto& strip : strips) {
                for (const auto& p : strip) list->PathLineTo({static_cast<float>(p.x), static_cast<float>(p.y)});
                list->PathStroke(ink, ImDrawFlags_None, width * scale);
            }
    }

    void DrawTrailControls(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (s.galleryOpen || RespawnActive(model)) return;
        auto prefs = *model.preferences;
        bool changed = false;
        const float px = fusionui::kit::UiScale();
        const float bottom = frame.height - BottomBarHeight() - 16 * px;
        if (panel::Begin("##trailControls", {40 * px, bottom}, {0, 1},
                         std::min(820 * px * static_cast<float>(prefs.textScale), frame.width - 80 * px),
                         bottom - 112 * px, px, ImGuiWindowFlags_AlwaysVerticalScrollbar)) {
            panel::Heading(i18n::Text("EXPLORATION TRAIL").c_str());
            if (panel::Button(i18n::Text("Current session").c_str(), !prefs.trailAllSessions, px)) { prefs.trailAllSessions = false; changed = true; }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::Text("A session begins when you load a save or start a new game.").c_str());
            ImGui::SameLine();
            if (panel::Button(i18n::Text("All history").c_str(), prefs.trailAllSessions, px)) { prefs.trailAllSessions = true; changed = true; }
            ImGui::SameLine();
            if (panel::Button(i18n::Text("Close").c_str(), false, px)) s.trailPanel = s.trailPlaying = s.trailReplay = false;
            if (model.trail->full) panel::Note(i18n::Text("Storage limit reached. Recording paused; existing history is intact. Clear a region to make space.").c_str());

            const auto& points = s.trailSelection;
            if (points.empty()) {
                panel::Note((prefs.trailAllSessions ? i18n::Text("No recorded path in this region yet.") : i18n::Text("No outdoor path recorded in this region during the current session. Choose All history for older paths.")).c_str());
            } else {
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::Fill(IM_COL32(24, 28, 29, 255)));
                if (ImGui::BeginCombo("##trailSession", i18n::Text("Choose a recorded session / date").c_str())) {
                    if (ImGui::Selectable(i18n::Text("Entire displayed history").c_str())) SelectRange(s, 0, static_cast<int>(points.size()) - 1);
                    for (std::size_t first = 0; first < points.size();) {
                        std::size_t last = first;
                        while (last + 1 < points.size() && points[last + 1].session == points[first].session) ++last;
                        const auto label = i18n::Format("{} to {}", view::TrailDate(points[first].timestamp, prefs.twelveHourClock),
                                                       view::TrailDate(points[last].timestamp, prefs.twelveHourClock)) + std::format("###session{}", points[first].session);
                        if (ImGui::Selectable(label.c_str())) SelectRange(s, static_cast<int>(first), static_cast<int>(last));
                        first = last + 1;
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopStyleColor();
                if (ImGui::CollapsingHeader(i18n::Text("Date range (local time)").c_str())) {
                    if (ImGui::BeginTable("##trailDates", 2, ImGuiTableFlags_SizingStretchSame)) {
                        ImGui::TableNextColumn();
                        panel::Note(i18n::Text("From (local date and time)").c_str());
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputText("##trailFromDate", s.trailFromDate, sizeof(s.trailFromDate));
                        ImGui::TableNextColumn();
                        panel::Note(i18n::Text("To (local date and time)").c_str());
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputText("##trailToDate", s.trailToDate, sizeof(s.trailToDate));
                        ImGui::EndTable();
                    }
                    if (panel::Button(i18n::Text("Apply dates").c_str(), false, px)) {
                        const auto from = view::ParseTrailDate(s.trailFromDate), to = view::ParseTrailDate(s.trailToDate);
                        int first = -1, last = -1;
                        if (from && to && *from <= *to) for (std::size_t i = 0; i < points.size(); ++i)
                            if (points[i].timestamp >= *from && points[i].timestamp <= *to) {
                                if (first < 0) first = static_cast<int>(i);
                                last = static_cast<int>(i);
                            }
                        s.trailDateError = first < 0;
                        if (first >= 0) SelectRange(s, first, last);
                    }
                    ImGui::SameLine();
                    if (panel::Button(i18n::Text("Reset range").c_str(), false, px)) SelectRange(s, 0, static_cast<int>(points.size()) - 1);
                    if (s.trailDateError) panel::Note(i18n::Text("Use YYYY-MM-DD HH:MM:SS and a range containing recorded points.").c_str());
                    int from = s.trailFrom, to = s.trailTo;
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    const auto fromLabel = i18n::Format("From: {}", view::TrailDate(points[from].timestamp, prefs.twelveHourClock));
                    if (ImGui::SliderInt("##trailFrom", &from, 0, static_cast<int>(points.size()) - 1, fromLabel.c_str(), ImGuiSliderFlags_NoInput))
                        SelectRange(s, from, std::max(from, to));
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    const auto toLabel = i18n::Format("To: {}", view::TrailDate(points[to].timestamp, prefs.twelveHourClock));
                    if (ImGui::SliderInt("##trailTo", &to, s.trailFrom, static_cast<int>(points.size()) - 1, toLabel.c_str(), ImGuiSliderFlags_NoInput))
                        SelectRange(s, s.trailFrom, to);
                }
                int cursor = static_cast<int>(s.trailReplay ? s.trailCursor : s.trailTo);
                const auto cursorLabel = view::TrailDate(points[cursor].timestamp, prefs.twelveHourClock);
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::SliderInt("##trailPlayhead", &cursor, s.trailFrom, s.trailTo, cursorLabel.c_str(), ImGuiSliderFlags_NoInput)) {
                    s.trailCursor = cursor;
                    s.trailPlaying = false;
                    s.trailReplay = true;
                }
                if (panel::Button((s.trailPlaying ? i18n::Text("Pause") : i18n::Text("Play")).c_str(), s.trailPlaying, px, prefs.showTrail && s.trailFrom < s.trailTo)) {
                    if (!s.trailReplay || s.trailCursor >= s.trailTo) s.trailCursor = s.trailFrom;
                    s.trailReplay = true;
                    s.trailPlaying = !s.trailPlaying;
                }
                ImGui::SameLine();
                if (panel::Button(i18n::Text("Show range").c_str(), !s.trailReplay, px)) s.trailPlaying = s.trailReplay = false;
                ImGui::SameLine();
                const auto speed = i18n::Format("{}x speed", s.trailSpeed);
                if (panel::Button(speed.c_str(), false, px)) {
                    constexpr std::array speeds{1, 10, 30, 60, 120};
                    const auto at = std::find(speeds.begin(), speeds.end(), s.trailSpeed);
                    s.trailSpeed = at == speeds.end() || at + 1 == speeds.end() ? speeds.front() : *(at + 1);
                }
                panel::Note(i18n::Text("Playback skips loading and long idle gaps.").c_str());
            }
            if (ImGui::CollapsingHeader(i18n::Text("Recording settings / storage").c_str())) {
                if (ImGui::BeginTable("##trailToggles", 2, ImGuiTableFlags_SizingStretchSame)) {
                    ImGui::TableNextColumn();
                    if (panel::Toggle(i18n::Text("Record outdoor movement").c_str(), prefs.recordTrail, px)) { prefs.recordTrail = !prefs.recordTrail; changed = true; }
                    ImGui::TableNextColumn();
                    if (panel::Toggle(i18n::Text("Show trail on map").c_str(), prefs.showTrail, px)) { prefs.showTrail = !prefs.showTrail; changed = true; }
                    ImGui::EndTable();
                }
                ImGui::SetNextItemWidth(-FLT_MIN);
                int interval = static_cast<int>(prefs.trailInterval);
                if (ImGui::SliderInt("##trailInterval", &interval, 1, 60, i18n::Text("Every %d seconds").c_str())) {
                    prefs.trailInterval = interval;
                    changed = true;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::Text("Real seconds between samples while moving outdoors. Default: 5.").c_str());
                const auto storage = i18n::Format("All worlds: {:.1f} KiB / 8192 KiB saved. Standing still adds no samples.", model.trail->storedBytes / 1024.0);
                panel::Note(storage.c_str());
                if (!s.confirmClearTrail) {
                    if (panel::Button(i18n::Text("Clear this region...").c_str(), false, px, !model.trail->points.empty())) s.confirmClearTrail = true;
                } else {
                    panel::Note(i18n::Text("Remove every recorded session in this region from the current save?").c_str());
                    if (panel::Button(i18n::Text("Clear region history").c_str(), false, px)) {
                        Native("fullScreenMapClearTrail", nlohmann::json{{"world", s.world->id}}.dump());
                        s.confirmClearTrail = false;
                    }
                    ImGui::SameLine();
                    if (panel::Button(i18n::Text("Cancel").c_str(), false, px)) s.confirmClearTrail = false;
                }
            }
        }
        panel::End();
        if (changed) SavePreferences(s, prefs);
    }
}
