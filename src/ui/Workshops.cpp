#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "ui/MapClient.h"
#include "ui/Panels.h"
#include "ui/UiText.h"

#include <imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr ImU32 kTile = IM_COL32(24, 28, 29, 89);
        constexpr ImU32 kShortage = IM_COL32(0xFF, 0xB4, 0x54, 0xFF);

        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }

        void Wrapped(ImFont* font, float size, ImU32 color, const std::string& text) {
            ImGui::PushFont(font, size);
            ImGui::PushTextWrapPos(0);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }

        void DrawTiles(const std::vector<view::WorkshopStatRow>& rows, bool compact, float px) {
            const auto& fonts = theme::Fonts();
            const float gapX = (compact ? 12 : 10) * px, gapY = (compact ? 8 : 10) * px;
            const float width = (ImGui::GetContentRegionAvail().x - gapX) / 2;
            const float padX = (compact ? 8 : 10) * px, padY = (compact ? 6 : 10) * px;
            const float labelSize = Text(15), valueSize = Text(compact ? 22 : 25);
            const float height = compact ? std::max(labelSize, valueSize) + 2 * padY : labelSize + 5 * px + valueSize + 2 * padY;
            auto* list = ImGui::GetWindowDrawList();
            for (std::size_t i = 0; i < rows.size(); ++i) {
                if (i % 2) ImGui::SameLine(0, gapX);
                else if (i) ImGui::Dummy({0, gapY - ImGui::GetStyle().ItemSpacing.y});
                const auto& row = rows[i];
                const ImVec2 at = ImGui::GetCursorScreenPos();
                list->AddRectFilled(at, {at.x + width, at.y + height}, theme::Fill(kTile));
                list->AddRectFilled(at, {at.x + 2 * px, at.y + height}, row.shortage ? theme::WarningInk(kShortage) : theme::Edge());
                const ImU32 value = row.shortage ? theme::WarningInk(kShortage) : fusionui::kit::Accent();
                const float valueWidth = fonts.bold->CalcTextSizeA(valueSize, FLT_MAX, 0, row.value.c_str()).x;
                if (compact) {
                    list->AddText(fonts.regular, labelSize, {at.x + padX, at.y + (height - labelSize) / 2}, theme::Secondary(), row.label.c_str());
                    list->AddText(fonts.bold, valueSize, {at.x + width - padX - valueWidth, at.y + (height - valueSize) / 2}, value,
                                  row.value.c_str());
                } else {
                    list->AddText(fonts.regular, labelSize, {at.x + padX, at.y + padY}, theme::Secondary(), row.label.c_str());
                    list->AddText(fonts.bold, valueSize, {at.x + padX, at.y + padY + labelSize + 5 * px}, value, row.value.c_str());
                }
                ImGui::Dummy({width, height});
                if (row.shortage && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::Text("Local rating below population").c_str());
            }
        }
    }

    void DrawWorkshopStats(const UiState& s, const MapState& model, const RegionWorkshop& workshop, float px) {
        const auto& fonts = theme::Fonts();
        const bool compact = s.cardPreview;
        const bool expanded = model.preferences->workshopMode == "expanded";
        const auto rows = workshop.source ? view::StatRows(workshop.source->stats, expanded) : std::vector<view::WorkshopStatRow>{};
        if (workshop.source && workshop.source->underAttack) {
            const auto color = view::AttackColor(model.preferences->colorblindPalette == "off" && model.preferences->alternateColors ?
                "alternate" : model.preferences->colorblindPalette);
            Wrapped(fonts.bold, Text(20), theme::WarningInk(IM_COL32(color.r, color.g, color.b, 255)), i18n::Text("Under attack"));
        }
        ImGui::Dummy({0, (compact ? 14 : 18) * px - ImGui::GetStyle().ItemSpacing.y});
        if (rows.empty()) {
            Wrapped(fonts.regular, Text(15), theme::Secondary(), i18n::Text("Settlement stats unavailable."));
        } else {
            DrawTiles(rows, compact, px);
            if (!compact) ImGui::Dummy({0, 18 * px - ImGui::GetStyle().ItemSpacing.y});
        }
        if (compact || !expanded) return;
        if (workshop.source) {
            const auto& stats = workshop.source->stats;
            std::string balance = i18n::Text("Local surplus / shortage: ");
            bool first = true;
            for (const auto& [name, rating] : {std::pair{"Food", stats.food}, {"Water", stats.water}, {"Beds", stats.beds}}) {
                if (!first) balance += "  |  ";
                first = false;
                const auto amount = view::LocalBalance(stats.population, rating);
                balance += i18n::Text(name) + (amount ? std::format(" {:+.0f}", *amount) : " " + i18n::Text("unknown"));
            }
            Wrapped(fonts.regular, Text(16), theme::Ink(), balance);
        }
        if (std::ranges::any_of(rows, &view::WorkshopStatRow::shortage))
            Wrapped(fonts.regular, Text(15), theme::WarningInk(kShortage),
                    i18n::Text("! Local rating below population. Supply lines can share food and water; individual settlers may have "
                    "different needs."));
        if (!s.world->playerWorld) return;
        std::vector<view::Place> places;
        for (const auto& w : RegionWorkshops(s, model)) places.push_back({w.entry.name, w.entry.px, w.entry.py});
        for (const auto& m : s.markers)
            if (m.kind == view::MarkerKind::Location) places.push_back({m.name, m.px, m.py});
        const auto names = view::SupplyConnections(workshop.entry.px, workshop.entry.py, s.world->supplyLines, places);
        std::string text = i18n::Text("Supply connections: ");
        for (std::size_t i = 0; i < names.size(); ++i) text += (i ? ", " : "") + names[i];
        ImGui::Dummy({0, 12 * px - ImGui::GetStyle().ItemSpacing.y});
        Wrapped(fonts.regular, Text(18), theme::Ink(), names.empty() ? text + i18n::Text("None shown") : text);
    }

    void DrawWorkshopOverview(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        const bool expanded = model.preferences->workshopMode == "expanded";
        const float px = fusionui::kit::UiScale();
        auto workshops = RegionWorkshops(s, model);
        int owned = 0, needs = 0;
        for (const auto& workshop : workshops) {
            if (workshop.owned.value_or(false)) ++owned;
            if (workshop.source && view::WorkshopShortages(workshop.source->stats)) ++needs;
        }
        const auto summary = expanded ? i18n::Format("{} known in this region  |  {} owned  |  {} with local shortages", workshops.size(), owned, needs) :
            i18n::Format("{} known in this region  |  {} owned", workshops.size(), owned);
        panel::Note(summary.c_str());
        if (panel::Button(i18n::Text("Owned only").c_str(), s.workshopOwnedOnly, px)) s.workshopOwnedOnly = !s.workshopOwnedOnly;
        if (expanded) {
            ImGui::SameLine();
            if (panel::Button(i18n::Text("Needs supplies").c_str(), s.workshopNeedsOnly, px)) s.workshopNeedsOnly = !s.workshopNeedsOnly;
        }
        ImGui::SameLine();
        constexpr const char* sorts[]{"Name", "Needs attention", "Population (most)", "Happiness (lowest)"};
        ImGui::SetNextItemWidth(220 * px * static_cast<float>(model.preferences->textScale));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::Fill(IM_COL32(24, 28, 29, 255)));
        const auto sort = !expanded && s.workshopSort == view::WorkshopSort::Shortages ? view::WorkshopSort::Name : s.workshopSort;
        if (ImGui::BeginCombo("##workshopSort", i18n::Text(sorts[static_cast<int>(sort)]).c_str())) {
            for (int i = 0; i < 4; ++i) if ((expanded || i != 1) && ImGui::Selectable(i18n::Text(sorts[i]).c_str(), static_cast<int>(sort) == i))
                s.workshopSort = static_cast<view::WorkshopSort>(i);
            ImGui::EndCombo();
        }
        ImGui::PopStyleColor();
        std::erase_if(workshops, [&](const RegionWorkshop& workshop) {
            return (s.workshopOwnedOnly && !workshop.owned.value_or(false)) ||
                   (expanded && s.workshopNeedsOnly && (!workshop.source || !view::WorkshopShortages(workshop.source->stats)));
        });
        std::stable_sort(workshops.begin(), workshops.end(), [&](const RegionWorkshop& a, const RegionWorkshop& b) {
            return view::WorkshopBefore(a.source ? a.source->stats : view::WorkshopStats{}, a.entry.name,
                                         b.source ? b.source->stats : view::WorkshopStats{}, b.entry.name, sort);
        });
        panel::Note((expanded ? i18n::Text("Food, water and beds show the local surplus (+) or shortage (-) versus population. Supply lines can share food and water.") :
            i18n::Text("Basic settlement ratings. Select a settlement for its full ratings.")).c_str());
        if (workshops.empty()) { panel::Note(i18n::Text("No settlements match these filters.").c_str()); return; }
        const float rowHeight = ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2;
        const float available = frame.height - BottomBarHeight() - 148 * px - ImGui::GetCursorPosY();
        const float height = std::min(std::max(80 * px, available),
                                      (static_cast<float>(workshops.size()) + 1) * rowHeight + 6 * px);
        const auto clock = MakeClock(model);
        if (ImGui::BeginTable("##settlementOverview", 8, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH |
                              ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingStretchProp, {0, height})) {
            ImGui::TableSetupColumn(i18n::Text("Settlement").c_str(), ImGuiTableColumnFlags_WidthStretch, 3.0F);
            for (const auto* heading : {"People", "Happy", "Food", "Water", "Beds", "Defense", "Travel"})
                ImGui::TableSetupColumn(i18n::Text(heading).c_str(), ImGuiTableColumnFlags_WidthStretch, 1.0F);
            ImGui::TableSetupScrollFreeze(0, 1);
            ImGui::TableHeadersRow();
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(workshops.size()));
            while (clipper.Step()) for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index) {
                const auto& workshop = workshops[index];
                ImGui::PushID(workshop.entry.id.c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                if (ImGui::Selectable(workshop.entry.name.c_str(), s.selectedActivity == workshop.entry.id,
                                      ImGuiSelectableFlags_SpanAllColumns))
                    OpenActivity(s, model, workshop.entry.id, {}, UiState::ActivityAnchor{true, workshop.entry.id}, ViewportOf(frame));
                const auto arrival = workshop.travelMin ? view::ArrivalText(clock, *workshop.travelMin) : std::string();
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s\n%s%s", workshop.entry.name.c_str(),
                    (!workshop.owned ? i18n::Text("Ownership unknown") : *workshop.owned ? i18n::Text("Owned") : i18n::Text("Not owned")).c_str(),
                    (expanded ? i18n::Text("Select for ratings and supply connections.") : i18n::Text("Select for ratings.")).c_str(),
                    arrival.empty() ? "" : ("\n" + i18n::Format("Arrive {}", arrival)).c_str());
                const auto stats = workshop.source ? workshop.source->stats : view::WorkshopStats{};
                const auto value = [](std::optional<double> amount, bool signedValue = false, bool percent = false) {
                    ImGui::TableNextColumn();
                    if (!amount || !std::isfinite(*amount)) { ImGui::TextUnformatted("--"); return; }
                    const auto text = signedValue ? std::format("{:+.0f}{}", *amount, *amount < 0 ? " !" : "")
                                                 : std::format("{:.0f}{}", std::floor(*amount), percent ? "%" : "");
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(signedValue && *amount < 0 ? theme::WarningInk(kShortage) : theme::Ink()), "%s", text.c_str());
                };
                value(stats.population);
                value(stats.happiness, false, true);
                value(expanded ? view::LocalBalance(stats.population, stats.food) : stats.food, expanded);
                value(expanded ? view::LocalBalance(stats.population, stats.water) : stats.water, expanded);
                value(expanded ? view::LocalBalance(stats.population, stats.beds) : stats.beds, expanded);
                value(stats.defense);
                ImGui::TableNextColumn();
                ImGui::TextUnformatted(workshop.travelMin ? view::DurationText(*workshop.travelMin).c_str() : "--");
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
}
