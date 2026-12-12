#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "map/view/BackStack.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Panels.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstring>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr ImU32 kField = IM_COL32(0x18, 0x1C, 0x1D, 0xFF);
        constexpr std::array<std::pair<const char*, const char*>, 4> kCategories{
            {{"note", "Note"}, {"loot", "Loot"}, {"return", "Return"}, {"home", "Home"}}};

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }

        void SubmitPin(UiState& s, bool remove) {
            auto& edit = *s.pinEdit;
            std::string name = edit.name;
            name.erase(0, name.find_first_not_of(" \t\r\n"));
            name.erase(name.find_last_not_of(" \t\r\n") + 1);
            if (!remove && name.empty()) {
                edit.error = i18n::Text("Enter a name for this pin.");
                return;
            }
            Native("fullScreenMapEditPin", nlohmann::json{{"id", edit.id},
                                                          {"world", edit.world},
                                                          {"px", edit.px},
                                                          {"py", edit.py},
                                                          {"category", edit.category},
                                                          {"name", name},
                                                          {"remove", remove}}
                                               .dump());
        }

        void DrawPinList(UiState& s, const fusionui::FrameContext& f) {
            const float px = Px(f);
            const auto vp = ViewportOf(f);
            if (panel::Begin("##pinList", {40 * px, f.height - BottomBarHeight() - 24 * px}, {0, 1}, 360 * px, f.height - 210 * px, px)) {
                panel::Heading(i18n::Text("SAVED PINS").c_str());
                ImGui::PushFont(nullptr, Text(15));
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Secondary()), "%s", i18n::Text("This region \xC2\xB7 saved with your character").c_str());
                ImGui::PopFont();
                if (panel::Button(i18n::Text("Pin map center").c_str(), false, px)) {
                    double cx = 0, cy = 0;
                    view::ScreenToMap(s.view, vp.width / 2, vp.height / 2, cx, cy);
                    OpenPinEditor(s, cx, cy);
                }
                std::vector<const view::Marker*> pins;
                for (const auto& m : s.markers)
                    if (m.kind == view::MarkerKind::Pin) pins.push_back(&m);
                std::stable_sort(pins.begin(), pins.end(), [](const view::Marker* a, const view::Marker* b) { return a->name < b->name; });
                if (pins.empty()) ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Secondary()), "%s", i18n::Text("No saved pins in this region.").c_str());
                for (const auto* pin : pins) {
                    ImGui::PushID(pin->id.c_str());
                    const std::string label = pin->name + " \xC2\xB7 " + i18n::Text(view::PinCategoryName(pin->pinCategory));
                    if (panel::ListRow(label.c_str(), px)) {
                        const auto chosen = *pin;
                        view::CenterOn(s.view, chosen.px, chosen.py, vp, s.world->mapW, s.world->mapH);
                        OpenPinEditor(s, chosen.px, chosen.py, chosen.name, PinIdOf(chosen), chosen.pinCategory);
                    }
                    ImGui::PopID();
                    if (!s.pinList) break;  // the editor replaced the list
                }
            }
            panel::End();
        }

        void DrawPinEditor(UiState& s, const fusionui::FrameContext& f) {
            const float px = Px(f);
            auto& edit = *s.pinEdit;
            const bool appearing = edit.focusName;
            if (appearing) ImGui::SetNextWindowFocus();
            bool save = false, remove = false, cancel = false;
            if (panel::Begin("##pinEditor", {f.width - 40 * px, 120 * px}, {1, 0}, 390 * px, f.height - 240 * px, px)) {
                panel::Heading((edit.id ? i18n::Text("EDIT PIN") : i18n::Text("SAVE PIN")).c_str());
                ImGui::Dummy({0, 8 * px});
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Ink()), "%s", i18n::Text("Name").c_str());
                ImGui::PushFont(nullptr, Text(20));
                ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::Fill(kField));
                ImGui::PushStyleColor(ImGuiCol_Border, theme::Edge());
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10 * px, 10 * px});
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (appearing) ImGui::SetKeyboardFocusHere();
                if (ImGui::InputText("##pinName", edit.name, sizeof(edit.name), ImGuiInputTextFlags_EnterReturnsTrue)) save = true;
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
                ImGui::PopFont();

                panel::CardRule(px);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8 * px, 8 * px});
                for (std::size_t i = 0; i < kCategories.size(); ++i) {
                    if (i) ImGui::SameLine();
                    if (panel::Button(i18n::Text(kCategories[i].second).c_str(), edit.category == kCategories[i].first, px)) edit.category = kCategories[i].first;
                }
                ImGui::PopStyleVar();
                if (!edit.error.empty()) {
                    ImGui::Dummy({0, 2 * px});
                    ImGui::PushTextWrapPos(0);
                    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Warning), "%s", edit.error.c_str());
                    ImGui::PopTextWrapPos();
                }
                panel::CardRule(px);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8 * px, 8 * px});
                save = panel::Button(i18n::Text("Save").c_str(), false, px) || save;
                if (edit.id) {
                    ImGui::SameLine();
                    remove = panel::Button(i18n::Text("Delete").c_str(), false, px);
                }
                ImGui::SameLine();
                cancel = panel::Button(i18n::Text("Cancel").c_str(), false, px);
                ImGui::PopStyleVar();
            }
            panel::End();
            edit.focusName = false;
            if (cancel) s.pinEdit.reset();
            else if (save || remove) SubmitPin(s, remove);
        }
    }

    std::uint32_t PinIdOf(const view::Marker& pin) {
        std::uint32_t id = 0;
        const std::string_view digits = std::string_view(pin.id).substr(pin.id.find(':') + 1);
        std::from_chars(digits.data(), digits.data() + digits.size(), id);
        return id;
    }

    void OpenPinEditor(UiState& s, double px, double py, std::string_view name, std::uint32_t id, std::string_view category) {
        if (!ValidMapPoint(s, px, py)) return;
        UiState::PinEdit edit;
        edit.id = id;
        edit.world = s.world->id;
        edit.px = px;
        edit.py = py;
        edit.category = category.empty() ? "note" : std::string(category);
        std::string text(name);
        if (text.empty()) {
            const auto pins = std::count_if(s.markers.begin(), s.markers.end(), [](const view::Marker& m) { return m.kind == view::MarkerKind::Pin; });
            text = i18n::Format("Pin {}", pins + 1);
        }
        // Cut on a UTF-8 boundary.
        std::size_t length = std::min(text.size(), sizeof(edit.name) - 1);
        while (length > 0 && length < text.size() && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80) --length;
        std::memcpy(edit.name, text.data(), length);
        s.menu.reset();
        s.pinList = s.options = false;
        s.pinEdit = std::move(edit);
    }

    void DrawPins(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (model.pinEditResults != s.seenPinResults) {
            s.seenPinResults = model.pinEditResults;
            if (s.pinEdit) {
                if (model.pinEditResult == "ok") s.pinEdit.reset();
                else s.pinEdit->error = model.pinEditResult;
            }
        }
        if (!s.world || s.options || model.nuke->active) return;
        if (s.pinList) DrawPinList(s, frame);
        if (s.pinEdit) DrawPinEditor(s, frame);
    }

    namespace {
        view::BackState BackStateOf(const UiState& s) {
            const bool card = s.selectedActivity.has_value();
            return {.travel = s.travel.has_value(), .photoGallery = s.galleryOpen, .missions = !s.missionKind.empty(),
                    .questPreview = card && s.cardPreview, .nukeCandidate = s.nukeCandidate.has_value(), .searchResults = s.resultsOpen,
                    .pinEditor = s.pinEdit.has_value() && !s.options, .pinList = s.pinList, .contextMenu = s.menu.has_value(),
                    .locationList = s.locationList,
                    .options = s.options || s.trailPanel, .card = card && !s.cardPreview,
                    .cardExpanded = s.expandedQuest, .activityPanel = s.activityPanel && !s.nukeTargeting,
                    .nukeTargeting = s.nukeTargeting};
        }
    }

    bool CloseTopOverlay(UiState& s) {
        using view::BackTarget;
        switch (view::NextBack(BackStateOf(s))) {
        case BackTarget::Travel: s.travel.reset(); break;
        case BackTarget::QuestPreview:
        case BackTarget::Card: CloseActivityCard(s); break;
        case BackTarget::CardCollapse: s.expandedQuest = false; break;
        case BackTarget::SearchResults:
            s.resultsOpen = false;
            s.searchMode.clear();
            ImGui::SetWindowFocus(nullptr);
            break;
        case BackTarget::PinEditor: s.pinEdit.reset(); break;
        case BackTarget::PinList: s.pinList = false; break;
        case BackTarget::ContextMenu: s.menu.reset(); break;
        case BackTarget::LocationList: s.locationList = false; break;
        case BackTarget::Options: s.options = s.trailPanel = s.trailPlaying = s.trailReplay = false; break;
        case BackTarget::ActivityPanel: SetActivityPanel(s, false); break;
        case BackTarget::Missions: BackMission(s); break;
        case BackTarget::PhotoGallery: BackGallery(s); break;
        case BackTarget::NukeCandidate: BackToNukeAim(s); break;
        case BackTarget::NukeCancel: Native("fullScreenMapNukeTargetCancel"); break;
        default: return false;
        }
        return true;
    }

    int OpenOverlays(const UiState& s) {
        const auto b = BackStateOf(s);
        return int(b.travel) + int(b.questPreview) + int(b.searchResults) + int(b.pinEditor) + int(b.pinList) + int(b.contextMenu) + int(b.locationList) +
               int(b.options) + int(b.card) + int(b.card && b.cardExpanded) + int(b.activityPanel) +
               int(b.nukeCandidate) + int(b.nukeTargeting) + int(b.missions) +
               int(b.photoGallery);
    }
}
