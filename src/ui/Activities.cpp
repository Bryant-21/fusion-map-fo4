#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "map/MarkerList.h"
#include "map/view/QuestList.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Panels.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr ImU32 kDone = IM_COL32(0xAE, 0xBB, 0xA4, 0xFF);
        constexpr ImU32 kFailed = IM_COL32(0xF6, 0x72, 0x59, 0xFF);
        constexpr auto kRefreshInterval = std::chrono::seconds(1);
        constexpr auto kTrackPending = std::chrono::milliseconds(2500);

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }
        ImVec4 Vec(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

        double NowMs() {
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }

        // A quest / event from setActivities, or a region workshop.
        struct Item {
            const view::Activity* base = nullptr;
            const ActivityEntry* detail = nullptr;
            const RegionWorkshop* workshop = nullptr;
        };

        std::vector<Item> Items(const MapState& model, const std::vector<RegionWorkshop>& workshops, bool events) {
            std::vector<Item> items;
            for (const auto& entry : model.activities->entries)
                if (events || entry.base.kind != "event") items.push_back({&entry.base, &entry, nullptr});
            for (const auto& w : workshops) items.push_back({&w.entry, nullptr, &w});
            return items;
        }

        const Item* Find(const std::vector<Item>& items, const std::string& id) {
            const auto it = std::find_if(items.begin(), items.end(), [&](const Item& item) { return item.base->id == id; });
            return it == items.end() ? nullptr : &*it;
        }

        std::vector<const ActivityMarker*> TargetsFor(const UiState& s, const MapState& model, const std::string& id) {
            std::vector<const ActivityMarker*> targets;
            for (const auto& target : model.activities->markers)
                if (target.marker.activity == id && ValidMapPoint(s, target.marker.px, target.marker.py)) targets.push_back(&target);
            return targets;
        }

        struct Target {
            std::string id, sym, destination;
            double px = 0, py = 0;
            bool valid = false;
            int index = 0, count = 0;
        };

        Target SelectedTarget(const UiState& s, const MapState& model, const Item& item) {
            Target t;
            const auto targets = item.workshop ? std::vector<const ActivityMarker*>{} : TargetsFor(s, model, item.base->id);
            t.count = static_cast<int>(targets.size());
            const auto remembered = s.questTargets.find(item.base->id);
            auto it = targets.end();
            if (remembered != s.questTargets.end())
                it = std::find_if(targets.begin(), targets.end(), [&](const ActivityMarker* m) { return m->marker.id == remembered->second; });
            if (it == targets.end() && !targets.empty()) it = targets.begin();
            if (it != targets.end()) {
                const auto& m = (*it)->marker;
                t = {m.id, m.sym, m.destination, m.px, m.py, true, static_cast<int>(it - targets.begin()), t.count};
                return t;
            }
            t.sym = item.base->sym;
            t.px = item.base->px;
            t.py = item.base->py;
            t.valid = item.base->hasPoint && ValidMapPoint(s, t.px, t.py);
            return t;
        }

        double QuestDistance(const MapState& model, const std::string& id) {
            double best = std::numeric_limits<double>::infinity();
            for (const auto& target : model.activities->markers)
                if (target.marker.activity == id && target.distance) best = std::min(best, *target.distance);
            return best;
        }

        std::string IconSymbol(const MapState& model, const Item& item) {
            for (const auto& target : model.activities->markers)
                if (target.marker.activity == item.base->id && target.marker.px == item.base->px && target.marker.py == item.base->py &&
                    !target.marker.sym.empty())
                    return target.marker.sym;
            if (!item.base->sym.empty()) return item.base->sym;
            return item.base->kind == "event" ? "fo76_PublicEvent" : item.base->kind == "workshop" ? "fo4_Settlement" : "fo4_Quest";
        }

        void DrawIcon(MapClient& client, ImDrawList* list, const std::string& sym, ImVec2 center, float size) {
            if (sym == "b21_NukeZone" || sym == "b21_NukeInbound") {
                DrawNukeIcon(client, list, center, size, sym == "b21_NukeInbound");
                return;
            }
            const auto& colorblindPalette = client.Model().preferences->colorblindPalette;
            if (DrawBuiltinIcon(list, sym, center, size, 1.0F, colorblindPalette)) return;
            const auto p = view::QuestPaletteFor(colorblindPalette);
            const auto col = [](view::Rgb c) { return IM_COL32(c.r, c.g, c.b, 255); };
            fusionui::icons::Draw(list, sym, center, size, {col(p.shadow), col(p.dim), col(p.mid), col(p.bright)});
        }

        std::string StatusText(const UiState& s, const MapState& model, const Item& item) {
            const auto& e = *item.base;
            std::string status = item.workshop ? (!item.workshop->owned ? i18n::Text("In this region") : *item.workshop->owned ? i18n::Text("Owned") : i18n::Text("Not owned"))
                               : e.kind == "event" ? i18n::Text("In progress")
                               : e.tracked         ? i18n::Text("Tracked")
                                                   : i18n::Text("Not tracked");
            if (item.workshop && item.workshop->travelMin) {
                const auto minutes = *item.workshop->travelMin;
                status += " \xC2\xB7 " + view::DurationText(minutes);
                if (const auto arrival = view::ArrivalText(MakeClock(model), minutes); !arrival.empty())
                    status += " \xC2\xB7 " + i18n::Format("Arrive {}", arrival);
            }
            if (!(e.hasPoint && ValidMapPoint(s, e.px, e.py))) status += i18n::Text(" \xC2\xB7 No target on this map");
            return status;
        }

        std::string TypeText(const Item& item) {
            const auto& e = *item.base;
            if (item.workshop) {
                const auto& owned = item.workshop->owned;
                return !owned ? i18n::Text("WORKSHOP \xC2\xB7 OWNERSHIP UNKNOWN") : *owned ? i18n::Text("WORKSHOP \xC2\xB7 OWNED") : i18n::Text("WORKSHOP \xC2\xB7 NOT OWNED");
            }
            if (e.kind == "event") return i18n::Text("PUBLIC EVENT \xC2\xB7 IN PROGRESS");
            return e.tracked ? i18n::Text("QUEST \xC2\xB7 TRACKED") : i18n::Text("QUEST");
        }

        void PersistActivityPanel(const UiState& s) {
            Native("fullScreenMapSetSetting", nlohmann::json{{"activityOpen", s.activityPanel}, {"activityTab", s.activityMode}}.dump());
        }

        std::string PreferredMode(const MapState& model, bool events) {
            const auto& tab = model.config->activityTab;
            if (tab == "workshop" || tab == "quest") return tab;
            return events ? "event" : "quest";
        }

        bool ActivityRow(MapClient& client, const std::string& sym, const std::string& name, const std::string& status, float px,
                         bool& hovered) {
            const auto& fonts = theme::Fonts();
            const float nameSize = Text(20), statusSize = Text(15), icon = 32 * px, pad = 8 * px, gap = 12 * px;
            const float wrap = ImGui::GetContentRegionAvail().x - pad * 2 - icon - gap;
            const ImVec2 nameExtent = fonts.regular->CalcTextSizeA(nameSize, FLT_MAX, wrap, name.c_str());
            const ImVec2 statusExtent = fonts.regular->CalcTextSizeA(statusSize, FLT_MAX, wrap, status.c_str());
            const float textHeight = nameExtent.y + 4 * px + statusExtent.y;
            const ImVec2 size{ImGui::GetContentRegionAvail().x, std::max(icon, textHeight) + 24 * px};
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = ImGui::InvisibleButton("##row", size, ImGuiButtonFlags_EnableNav);
            hovered = ImGui::IsItemHovered();
            auto* list = ImGui::GetWindowDrawList();
            const ImVec2 max{at.x + size.x, at.y + size.y};
            const bool hot = hovered || fusionui::kit::ItemNavFocused();
            if (hot) theme::RowHover(list, at, max);
            list->AddLine({at.x, max.y - 1}, {max.x, max.y - 1}, theme::Edge());
            const float midY = at.y + size.y / 2;
            DrawIcon(client, list, sym, {at.x + pad + icon / 2, midY}, icon);
            const float textX = at.x + pad + icon + gap, textY = midY - textHeight / 2;
            list->AddText(fonts.regular, nameSize, {textX, textY}, theme::RowInk(hot, theme::Ink()), name.c_str(), nullptr, wrap);
            list->AddText(fonts.regular, statusSize, {textX, textY + nameExtent.y + 4 * px}, theme::RowInk(hot, theme::Secondary()), status.c_str(), nullptr, wrap);
            return pressed;
        }

        void WrappedText(ImFont* font, float size, ImU32 color, const std::string& text) {
            ImGui::PushFont(font, size);
            ImGui::PushTextWrapPos(0);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }

        void ObjectiveLine(const Objective& o, float px) {
            const auto& fonts = theme::Fonts();
            const char* mark = o.state == Objective::State::Done ? "\xE2\x9C\x93" : o.state == Objective::State::Failed ? "\xC3\x97" : "\xE2\x97\x86";
            const ImU32 color = o.state == Objective::State::Done ? theme::Muted(kDone) : o.state == Objective::State::Failed ? theme::WarningInk(kFailed) : theme::Ink();
            const ImU32 markColor = o.state == Objective::State::Failed ? theme::WarningInk(kFailed) : fusionui::kit::Accent();
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddText(fonts.regular, Text(14), {at.x, at.y + 3 * px}, markColor, mark);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 23 * px);
            WrappedText(fonts.regular, Text(20), color, o.text);
            ImGui::Dummy({0, 6 * px});
        }

        bool ExpandPrompt(bool compact, float px) {
            const auto& fonts = theme::Fonts();
            const std::string caption = theme::Caption(compact ? i18n::Text("EXPAND") : i18n::Text("COLLAPSE"));
            const char* label = caption.c_str();
            const char* arrow = compact ? "\xE2\x86\x91" : "\xE2\x86\x93";
            const float labelSize = Text(18), cap = 26 * px, gap = 8 * px;
            const ImVec2 text = fonts.bold->CalcTextSizeA(labelSize, FLT_MAX, 0, label);
            const ImVec2 size{text.x + gap + cap, std::max(cap, text.y)};
            ImGui::SameLine();
            ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - size.x);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = ImGui::InvisibleButton("##expand", size);
            const bool hot = ImGui::IsItemHovered();
            auto* list = ImGui::GetWindowDrawList();
            list->AddText(fonts.bold, labelSize, {at.x, at.y + (size.y - text.y) / 2}, hot ? fusionui::kit::Accent() : theme::Ink(), label);
            const ImVec2 c{at.x + text.x + gap + cap / 2, at.y + size.y / 2};
            list->AddCircleFilled(c, cap / 2, hot ? fusionui::kit::Accent() : theme::Ink());
            const float arrowSize = Text(20);
            auto* keyFont = fusionui::common::CurrentFonts().bold;
            const ImVec2 glyph = keyFont->CalcTextSizeA(arrowSize, FLT_MAX, 0, arrow);
            list->AddText(keyFont, arrowSize, {c.x - glyph.x / 2, c.y - glyph.y / 2}, theme::DarkOnGold, arrow);
            return pressed;
        }

        std::string QuestTabText(std::string_view tab) {
            return tab == "main" ? i18n::Text("Main") : tab == "side" ? i18n::Text("Side") : tab == "misc" ? i18n::Text("Misc") : i18n::Text("All");
        }

        std::string QuestSortText(std::string_view sort) {
            return sort == "nearest" ? i18n::Text("Sort: Nearest") : sort == "name" ? i18n::Text("Sort: A-Z")
                 : sort == "recent"  ? i18n::Text("Sort: Recent")  : i18n::Text("Sort: Tracked");
        }

        // Keeps a button of natural width on the last one's line while it fits.
        void FlowButton(const std::string& label, float gap) {
            const float width = ImGui::CalcTextSize(theme::Caption(label.c_str()).c_str(), nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
            if (ImGui::GetItemRectMax().x + gap + width <= ImGui::GetCurrentWindow()->WorkRect.Max.x) ImGui::SameLine(0, gap);
        }

        void DrawPanel(MapClient& client, UiState& s, const MapState& model, const fusionui::FrameContext& f,
                       const std::vector<Item>& items, bool events, bool focus, std::optional<std::string>& hoverId) {
            const float px = Px(f);
            const float toolbarTop = f.height - BottomBarHeight();
            const bool expandedWorkshops = model.preferences->workshopMode == "expanded";
            const float panelWidth = s.activityMode == "workshop" &&
                (f.device == fusionui::Device::Gamepad || !s.activityCompact) ?
                std::min(820 * px * static_cast<float>(model.preferences->textScale), f.width - 80 * px) : 360 * px;
            if (!panel::Begin("##activityPanel", {40 * px, toolbarTop - 16 * px}, {0, 1}, panelWidth,
                              std::max(0.0F, toolbarTop - 128 * px), px)) {
                panel::End();
                return;
            }
            const std::string heading = events ? i18n::Text("WORLD ACTIVITY") : i18n::Text("QUESTS");
            const bool keyboard = f.device != fusionui::Device::Gamepad;
            const bool compact = keyboard && s.activityCompact;
            const std::string questTab = model.preferences->questTab;
            const std::string questSort = s.activityMode == "quest" ? model.preferences->questSort : "tracked";
            panel::Heading((s.activityMode == "workshop" ? i18n::Text("WORKSHOPS") : heading).c_str());
            if (keyboard && ExpandPrompt(compact, px)) s.activityCompact = !s.activityCompact;

            // The compact list hides its tabs.
            if (compact && s.activityMode == "quest" && questTab != "all") panel::Note(QuestTabText(questTab).c_str());
            ImGui::Dummy({0, 12 * px});
            if (!compact) {
                std::vector<std::pair<const char*, const char*>> tabs;
                if (events) tabs.emplace_back("Events", "event");
                tabs.emplace_back("Quests", "quest");
                tabs.emplace_back("Workshops", "workshop");
                const float gap = 12 * px;
                const float tabWidth = (ImGui::GetContentRegionAvail().x - gap * static_cast<float>(tabs.size() - 1)) / static_cast<float>(tabs.size());
                for (std::size_t i = 0; i < tabs.size(); ++i) {
                    if (i) ImGui::SameLine(0, gap);
                    if (panel::Button(i18n::Text(tabs[i].first).c_str(),s.activityMode == tabs[i].second, px, true, 0, tabWidth)) {
                        s.activityMode = tabs[i].second;
                        PersistActivityPanel(s);
                    }
                    if (focus && s.activityMode == tabs[i].second) {
                        ImGui::FocusItem();
                        ImGui::SetNavCursorVisible(true);
                    }
                }
                panel::CardRule(px);

                if (s.activityMode == "quest") {
                    auto prefs = *model.preferences;
                    for (const auto tab : view::quests::Tabs) {
                        const auto label = QuestTabText(tab) + "###questTab" + std::string(tab);
                        if (tab != view::quests::Tabs.front()) FlowButton(label, 8 * px);
                        if (panel::Button(label.c_str(), prefs.questTab == tab, px)) {
                            prefs.questTab = tab;
                            SavePreferences(s, prefs);
                        }
                    }
                    if (panel::Button(i18n::Text("Tracked only").c_str(), s.trackedOnly, px)) s.trackedOnly = !s.trackedOnly;
                    const auto sort = QuestSortText(prefs.questSort) + "###sort";
                    FlowButton(sort, 8 * px);
                    if (panel::Button(sort.c_str(), false, px)) {
                        prefs.questSort = view::quests::NextSort(prefs.questSort);
                        SavePreferences(s, prefs);
                    }
                    ImGui::Dummy({0, 4 * px});
                }
            }

            if (s.activityMode == "workshop") {
                auto prefs = *model.preferences;
                if (panel::Button((i18n::Text("Standard") + "##workshopMode").c_str(),!expandedWorkshops, px)) {
                    prefs.workshopMode = "standard";
                    SavePreferences(s, prefs);
                }
                ImGui::SameLine();
                if (panel::Button((i18n::Text("Expanded") + "##workshopMode").c_str(),expandedWorkshops, px)) {
                    prefs.workshopMode = "expanded";
                    SavePreferences(s, prefs);
                }
                ImGui::Dummy({0, 4 * px});
            }
            if (s.activityMode == "workshop" && !compact) {
                DrawWorkshopOverview(client, f);
                panel::End();
                return;
            }

            std::vector<const Item*> rows;
            for (const auto& item : items) {
                const bool workshop = item.workshop != nullptr;
                if (s.activityMode == "workshop" ? !workshop : workshop || item.base->kind != s.activityMode) continue;
                if (s.activityMode == "quest" && s.trackedOnly && !item.base->tracked) continue;
                if (s.activityMode == "quest" && !view::quests::InTab(questTab, item.detail->category)) continue;
                rows.push_back(&item);
            }
            std::stable_sort(rows.begin(), rows.end(), [&](const Item* a, const Item* b) {
                const auto row = [&](const Item& item) {
                    return view::quests::Row{item.base->name, item.base->tracked, questSort == "nearest" ? QuestDistance(model, item.base->id) : 0,
                                             item.detail ? item.detail->recent : -1};
                };
                return view::quests::Before(row(*a), row(*b), questSort);
            });
            constexpr std::size_t kCompactRows = 3;
            std::vector<const OverlaysState::Zone*> zones;
            if (s.activityMode == "event")
                for (const auto& zone : model.overlays->zones)
                    if (ValidMapPoint(s, zone.px, zone.py)) zones.push_back(&zone);
            if (compact) {
                if (zones.size() > kCompactRows) zones.resize(kCompactRows);
                if (rows.size() > kCompactRows - zones.size()) rows.resize(kCompactRows - zones.size());
            }

            ImGui::SetNextWindowSizeConstraints({0, 0}, {FLT_MAX, std::max(80 * px, std::min(f.height - 360 * px,
                toolbarTop - 148 * px - ImGui::GetCursorPosY()))});
            ImGui::BeginChild("##activityList", {0, 0}, ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_NavFlattened);
            if (rows.empty() && zones.empty()) {
                const bool debugAll = model.config->debug && model.config->showAll;
                const std::string empty = s.activityMode == "event"     ? i18n::Text("No public events are running.")
                                    : s.activityMode == "workshop" ? (debugAll ? i18n::Text("No settlements, player homes, or workshops in this region.")
                                                                               : i18n::Text("No owned or discovered workshops in this region."))
                                    : s.trackedOnly               ? i18n::Text("No tracked quests.")
                                    : questTab != "all"           ? i18n::Text("No quests of this type.")
                                                                  : i18n::Text("No current quests.");
                ImGui::Dummy({0, 22 * px});
                WrappedText(theme::Fonts().regular, Text(18), theme::Secondary(), empty);
                ImGui::Dummy({0, 22 * px});
            }
            for (std::size_t i = 0; i < zones.size(); ++i) {
                const auto& zone = *zones[i];
                ImGui::PushID(static_cast<int>(i));
                bool hovered = false;
                const auto status = zone.inbound && zone.remaining && *zone.remaining == 0 ? i18n::Text("Impact imminent") :
                    view::ZoneLabel(zone.remaining ? (zone.inbound ? i18n::Text("Impact in") : i18n::Text("Time remaining")) :
                                    (zone.inbound ? i18n::Text("Incoming strike") : i18n::Text("Active blast zone")), zone.remaining, zone.inbound);
                if (ActivityRow(client, zone.inbound ? "b21_NukeInbound" : "b21_NukeZone",
                                zone.inbound ? i18n::Text("Nuclear Strike Inbound") : i18n::Text("Nuke Blast Zone"), status, px, hovered)) {
                    CloseActivityCard(s);
                    s.menu.reset();
                    view::CenterOn(s.view, zone.px, zone.py, ViewportOf(f), s.world->mapW, s.world->mapH);
                }
                ImGui::PopID();
            }
            for (const auto* item : rows) {
                ImGui::PushID(item->base->id.c_str());
                bool hovered = false;
                if (ActivityRow(client, IconSymbol(model, *item), item->base->name, StatusText(s, model, *item), px, hovered))
                    OpenActivity(s, model, item->base->id, {}, UiState::ActivityAnchor{true, item->base->id}, ViewportOf(f));
                if (hovered) hoverId = item->base->id;
                ImGui::PopID();
            }
            ImGui::EndChild();
            panel::End();
        }

        bool CardButton(const char* label, float px, bool enabled = true) { return panel::Button(label, false, px, enabled); }

        std::optional<ImVec2> AnchoredPosition(const UiState& s, const fusionui::FrameContext& f, ImVec2 size) {
            if (!s.activityAnchor) return std::nullopt;
            const float px = Px(f);
            ImVec2 min, max;
            if (s.activityAnchor->list) {
                const auto* panelWindow = ImGui::FindWindowByName("##activityPanel");
                if (!panelWindow || !s.activityPanel) return std::nullopt;
                min = panelWindow->Pos;
                max = {min.x + panelWindow->Size.x, min.y + panelWindow->Size.y};
            } else {
                const auto it = std::find_if(s.markers.begin(), s.markers.end(), [&](const view::Marker& m) { return m.id == s.activityAnchor->id; });
                if (it == s.markers.end()) return std::nullopt;
                double sx = 0, sy = 0;
                view::MapToScreen(s.view, it->px, it->py, sx, sy);
                const float x = static_cast<float>(sx), y = static_cast<float>(sy);
                const float radius = CurrentMarkerSize(s, ViewportOf(f)) / 2;
                min = {x - radius, y - radius};
                max = {x + radius, y + radius};
            }
            const float gap = 12 * px, edge = 16 * px;
            float left = max.x + gap;
            if (left + size.x > f.width - edge) left = min.x - gap - size.x;
            const float top = s.activityAnchor->list ? max.y - size.y : min.y;
            const float bottom = f.height - BottomBarHeight() - gap;
            return ImVec2{std::max(edge, std::min(f.width - size.x - edge, left)), std::max(96 * px, std::min(bottom - size.y, top))};
        }

        void DrawCard(MapClient& client, UiState& s, const MapState& model, const fusionui::FrameContext& f, const Item& item,
                      bool& hovered) {
            const float px = Px(f);
            const auto& fonts = theme::Fonts();
            const auto& e = *item.base;
            const bool workshop = item.workshop != nullptr;
            const bool expanded = s.expandedQuest && !workshop;
            const auto target = SelectedTarget(s, model, item);
            const float width = expanded ? std::min(760 * px, f.width - 80 * px) : workshop && s.cardPreview ? 360 * px : 390 * px;

            const auto* previous = ImGui::FindWindowByName("##activityCard");
            const ImVec2 lastSize = previous ? previous->Size : ImVec2{width, 0};
            if (const auto at = AnchoredPosition(s, f, {width, lastSize.y})) ImGui::SetNextWindowPos(*at);
            else ImGui::SetNextWindowPos({f.width - 40 * px, 96 * px}, ImGuiCond_Always, {1, 0});
            ImGui::SetNextWindowSizeConstraints({width, 0}, {width, std::max(100 * px, f.height - 190 * px)});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::WindowFill());
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20 * px, 20 * px});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
            const bool open = ImGui::Begin("##activityCard", nullptr,
                                           ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor();
            hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            if (open) theme::Frame();
            if (!open) {
                ImGui::End();
                return;
            }
            if (s.cardPreview && hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                s.cardPreview = false;
                s.preview.Cancel();
            }
            auto* list = ImGui::GetWindowDrawList();
            const ImVec2 winPos = ImGui::GetWindowPos();
            if (theme::Fo76()) list->AddRectFilled(winPos, {winPos.x + ImGui::GetWindowWidth(), winPos.y + 3 * px}, fusionui::kit::Accent());
            const bool focusFirst = std::exchange(s.focusCard, false) && f.device == fusionui::Device::Gamepad;

            const ImVec2 cursor = ImGui::GetCursorPos();
            ImGui::SetCursorPos({ImGui::GetWindowWidth() - 10 * px - 36 * px, 10 * px});
            ImGui::PushFont(fonts.regular, Text(22));
            bool close = theme::Button("\xC3\x97##cardClose", {36 * px, 36 * px});
            ImGui::PopFont();
            if (focusFirst) {
                ImGui::FocusItem();
                ImGui::SetNavCursorVisible(true);
            }
            ImGui::SetCursorPos(cursor);

            ImGui::PushFont(fonts.regular, Text(16));
            ImGui::TextColored(Vec(fusionui::kit::Accent()), "%s", TypeText(item).c_str());
            ImGui::PopFont();
            ImGui::Dummy({0, 6 * px});

            const float iconSize = 32 * px;
            const ImVec2 nameAt = ImGui::GetCursorScreenPos();
            DrawIcon(client, list, target.sym.empty() ? IconSymbol(model, item) : target.sym, {nameAt.x + iconSize / 2, nameAt.y + iconSize / 2}, iconSize);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + iconSize + 12 * px);
            ImGui::PushTextWrapPos(ImGui::GetContentRegionMax().x - 24 * px);
            ImGui::PushFont(fonts.regular, Text(30));
            ImGui::TextColored(Vec(theme::Ink()), "%s", e.name.c_str());
            ImGui::PopFont();
            ImGui::PopTextWrapPos();
            ImGui::Dummy({0, 8 * px});

            if (!workshop) {
                if (CardButton(((expanded ? i18n::Text("Compact view") : i18n::Text("Expand quest info")) + "###expand").c_str(), px)) s.expandedQuest = !s.expandedQuest;
                ImGui::Dummy({0, 6 * px});
            }
            const auto art = expanded && item.detail ? QuestArtFor(s, model, item.detail->art) : nullptr;
            const float cardWidth = ImGui::GetContentRegionAvail().x, artWidth = std::min(280 * px, cardWidth * 0.4F);
            const bool columns = art && ImGui::BeginTable("##questArt", 2, ImGuiTableFlags_None, {cardWidth, 0});
            if (columns) {
                ImGui::TableSetupColumn("text", ImGuiTableColumnFlags_WidthStretch);
                ImGui::TableSetupColumn("art", ImGuiTableColumnFlags_WidthFixed, artWidth);
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(1);
                DrawQuestArt(client, art, artWidth);
                ImGui::TableSetColumnIndex(0);
            }
            if (!e.description.empty()) {
                WrappedText(fonts.regular, Text(18), theme::Ink(), e.description);
                ImGui::Dummy({0, 6 * px});
            }
            if (workshop) DrawWorkshopStats(s, model, *item.workshop, px);
            if (item.detail && e.kind == "event") {
                const auto& d = *item.detail;
                if (d.remainingSeconds && *d.remainingSeconds >= 0) {
                    const double elapsed = std::chrono::duration<double>(Clock::now() - s.activitiesAt).count();
                    const auto seconds = static_cast<int>(std::ceil(std::max(0.0, *d.remainingSeconds - elapsed)));
                    ImGui::PushFont(fonts.bold, Text(18));
                    ImGui::TextColored(Vec(fusionui::kit::Accent()), "%s %d:%02d", (d.phase == "starting" ? i18n::Text("Starts in") : i18n::Text("Ends in")).c_str(), seconds / 60, seconds % 60);
                    ImGui::PopFont();
                }
                if (!d.difficulty.empty()) WrappedText(fonts.regular, Text(18), theme::Ink(), i18n::Format("Difficulty: {}", d.difficulty));
                if (!d.rewards.empty()) {
                    ImGui::Dummy({0, 10 * px});
                    WrappedText(fonts.regular, Text(20), theme::Ink(), i18n::Text("Reward preview"));
                    for (const auto& reward : d.rewards) WrappedText(fonts.regular, Text(18), theme::Ink(), "\xE2\x80\xA2 " + reward);
                }
            }
            if (!workshop && target.count > 0) {
                ImGui::Dummy({0, 6 * px});
                if (target.count > 1) {
                    const auto targets = TargetsFor(s, model, e.id);
                    for (const int direction : {-1, 1}) {
                        if (direction > 0) ImGui::SameLine(0, 8 * px);
                        if (CardButton((direction < 0 ? i18n::Text("Previous target") : i18n::Text("Next target")).c_str(), px)) {
                            const auto& next = targets[static_cast<std::size_t>((target.index + direction + target.count) % target.count)]->marker;
                            s.questTargets[e.id] = next.id;
                            view::CenterOn(s.view, next.px, next.py, ViewportOf(f), s.world->mapW, s.world->mapH);
                        }
                    }
                }
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const float targetIcon = 20 * px;
                if (!target.sym.empty()) DrawIcon(client, list, target.sym, {at.x + targetIcon / 2, at.y + Text(18) * 0.6F}, targetIcon);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (target.sym.empty() ? 0 : targetIcon + 8 * px));
                WrappedText(fonts.regular, Text(18), theme::Secondary(), i18n::Format("Target {} of {}",target.index + 1, target.count));
                if (!target.destination.empty()) WrappedText(fonts.regular, Text(18), theme::Ink(), i18n::Format("Entrance to {}", target.destination));
            }
            if (expanded && item.detail) {
                ImGui::Dummy({0, 10 * px});
                WrappedText(fonts.regular, Text(20), theme::Ink(), i18n::Text("Quest objectives"));
                if (item.detail->objectives.empty())
                    WrappedText(fonts.regular, Text(18), theme::Secondary(), i18n::Text("No displayed objectives are available."));
                for (const auto& [state, label, color] : {std::tuple{Objective::State::Active, "Pending", theme::Ink()},
                                                          std::tuple{Objective::State::Done, "Completed", theme::Muted(kDone)},
                                                          std::tuple{Objective::State::Failed, "Failed", theme::WarningInk(kFailed)}}) {
                    const auto count = std::count_if(item.detail->objectives.begin(), item.detail->objectives.end(),
                                                     [&](const Objective& o) { return o.state == state && !o.text.empty(); });
                    if (!count) continue;
                    ImGui::Dummy({0, 10 * px});
                    WrappedText(fonts.regular, Text(19), color, std::format("{} \xC2\xB7 {}", i18n::Text(label), count));
                    for (const auto& o : item.detail->objectives)
                        if (o.state == state && !o.text.empty()) ObjectiveLine(o, px);
                }
            } else if (item.detail) {
                ImGui::Dummy({0, 12 * px});
                for (const auto& o : item.detail->objectives) ObjectiveLine(o, px);
            }
            if (!target.valid) {
                ImGui::Dummy({0, 10 * px});
                WrappedText(fonts.regular, Text(18), theme::Secondary(), i18n::Text("No target is available on this map."));
            }
            if (columns) ImGui::EndTable();

            if (!(workshop && s.cardPreview)) {
                panel::CardRule(px);
                ImGui::PushFont(nullptr, Text(18));
                const auto next = [&](const char* label) {
                    const float right = ImGui::GetItemRectMax().x + 8 * px + ImGui::CalcTextSize(label, nullptr, true).x +
                                        ImGui::GetStyle().FramePadding.x * 2;
                    if (right <= ImGui::GetCurrentWindow()->WorkRect.Max.x) ImGui::SameLine(0, 8 * px);
                };
                bool first = true;
                if (!workshop) {
                    const bool pending = s.trackPending && s.trackPending->first == e.id && Clock::now() < s.trackPending->second;
                    const std::string label = (pending ? i18n::Text("Updating\xE2\x80\xA6") : e.tracked ? i18n::Text("Stop tracking") : i18n::Text("Track")) + "###track";
                    if (CardButton(label.c_str(), px, !pending)) {
                        s.trackPending = std::pair{e.id, Clock::now() + kTrackPending};
                        Native("fullScreenMapTrackQuest",
                               nlohmann::json{{"id", std::strtoul(e.id.c_str(), nullptr, 10)}, {"tracked", !e.tracked}}.dump());
                    }
                    first = false;
                }
                if (!first) next(i18n::Text("Show on map").c_str());
                if (CardButton(i18n::Text("Show on map").c_str(), px, target.valid))
                    view::CenterOn(s.view, target.px, target.py, ViewportOf(f), s.world->mapW, s.world->mapH);
                next(i18n::Text("Place marker").c_str());
                if (CardButton(i18n::Text("Place marker").c_str(), px, target.valid && s.world->playerWorld)) AddWaypointAt(s, target.px, target.py);
                next(i18n::Text("Save named pin").c_str());
                if (CardButton(i18n::Text("Save named pin").c_str(), px, target.valid)) OpenPinEditor(s, target.px, target.py, e.name);
                ImGui::PopFont();
            }
            ImGui::End();
            if (close) CloseActivityCard(s);
        }

        bool PreviewAllowed(const UiState& s, const MapState& model, const fusionui::FrameContext& f) {
            return f.device != fusionui::Device::Gamepad && !s.options && !model.nuke->active && !(s.selectedActivity && !s.cardPreview);
        }
    }

    const ActivityMarker* AreaAt(const UiState& s, const MapState& model, float x, float y) {
        const auto vis = MakeVisibility(s, model);
        if (!vis.layers.quests) return nullptr;
        const ActivityMarker* hit = nullptr;
        for (const auto& area : model.activities->areas) {
            double cx = 0, cy = 0;
            view::MapToScreen(s.view, area.marker.px, area.marker.py, cx, cy);
            const double dx = (x - cx) / (area.rx * s.view.s);
            const double dy = (y - cy) / (area.ry * s.view.s);
            if (dx * dx + dy * dy <= 1) hit = &area;
        }
        return hit;
    }

    void CloseActivityCard(UiState& s) {
        s.preview.Cancel();
        s.cardPreview = false;
        s.selectedActivity.reset();
        s.activityAnchor.reset();
    }

    void OpenActivity(UiState& s, const MapState& model, const std::string& id, const std::string& targetId,
                      std::optional<UiState::ActivityAnchor> anchor, view::Viewport vp) {
        if (model.nuke->active || !s.world) return;
        s.preview.Cancel();
        s.cardPreview = false;
        s.activityAnchor = std::move(anchor);
        if (!targetId.empty()) s.questTargets[id] = targetId;
        if (s.selectedActivity != id) s.expandedQuest = false;
        s.selectedActivity = id;
        s.options = false;
        s.focusCard = true;
        const auto workshops = RegionWorkshops(s, model);
        const auto items = Items(model, workshops, EventsAvailable(*s.world));
        if (const auto* item = Find(items, id)) {
            const auto target = SelectedTarget(s, model, *item);
            if (target.valid) view::CenterOn(s.view, target.px, target.py, vp, s.world->mapW, s.world->mapH);
        }
    }

    void SetActivityPanel(UiState& s, bool open) {
        s.activityPanel = open;
        PersistActivityPanel(s);
    }

    void ToggleActivities(UiState& s, const MapState& model) {
        if (model.nuke->active || !s.world) return;
        if (s.cardPreview) CloseActivityCard(s);
        if (s.activityMode == "workshop") {
            s.activityMode = EventsAvailable(*s.world) || !model.overlays->zones.empty() ? "event" : "quest";
            s.activityPanel = true;
        } else {
            s.activityPanel = !s.activityPanel;
        }
        s.options = false;
        PersistActivityPanel(s);
        if (s.activityPanel) s.focusPanel = true;
    }

    void ExpandActivities(UiState& s, bool expand) {
        if (expand && !s.activityPanel) SetActivityPanel(s, true);
        if (!expand && s.activityPanel && s.activityCompact) SetActivityPanel(s, false);
        s.activityCompact = !expand;
    }

    void ToggleWorkshops(UiState& s) {
        if (s.cardPreview) CloseActivityCard(s);
        if (s.activityPanel && s.activityMode == "workshop") {
            s.activityPanel = false;
        } else {
            s.activityMode = "workshop";
            s.activityPanel = true;
            s.options = false;
            s.focusPanel = true;
        }
        PersistActivityPanel(s);
    }

    void DrawActivities(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (!s.world) return;
        const bool events = EventsAvailable(*s.world) || !model.overlays->zones.empty();
        const auto now = Clock::now();

        // On show the panel reopens as it was left; the card never does.
        if (model.showCount != s.activityShow) {
            s.activityShow = model.showCount;
            s.activityPanel = model.config->activityOpen && !model.nuke->active;
            s.activityMode = PreferredMode(model, events);
            CloseActivityCard(s);
            s.nextActivityRefresh = now;
        }
        if (now >= s.nextActivityRefresh) {
            s.nextActivityRefresh = now + kRefreshInterval;
            Native("fullScreenMapRefreshActivities");
        }
        if (!events && s.activityMode == "event") s.activityMode = "quest";

        const auto workshops = RegionWorkshops(s, model);
        const auto items = Items(model, workshops, events);
        if (model.activities->sequence != s.seenActivities) {
            s.seenActivities = model.activities->sequence;
            s.activitiesAt = now;
            if (s.selectedActivity && !Find(items, *s.selectedActivity) && !s.selectedActivity->starts_with("workshop")) {
                const bool wasPreview = s.cardPreview;
                CloseActivityCard(s);
                if (!wasPreview) ShowNotice(s, i18n::Text("This activity has ended."));
            }
        }
        if (s.options || model.nuke->active || RespawnActive(model) || DestinationPickActive(model)) {
            CloseActivityCard(s);
            // Hidden under the respawn or pick panel, it must not take Back either.
            if (RespawnActive(model) || DestinationPickActive(model)) s.activityPanel = false;
            return;
        }

        std::optional<std::string> hoverId;
        std::optional<UiState::ActivityAnchor> hoverAnchor;
        if (s.activityPanel) {
            const bool focus = std::exchange(s.focusPanel, false) && frame.device == fusionui::Device::Gamepad;
            DrawPanel(client, s, model, frame, items, events, focus, hoverId);
            if (hoverId) hoverAnchor = UiState::ActivityAnchor{true, *hoverId};
        }
        // Marker hover: quest targets, when quest previews are on. Workshop markers show only their tooltip;
        // their card opens from the marker menu's "Workshop details".
        if (!hoverId && s.hover && *s.hover < s.drawn.size()) {
            const auto& m = s.drawn[*s.hover];
            const auto* item = m.activity.empty() ? nullptr : Find(items, m.activity);
            if (item && item->base->kind == "quest" && model.preferences->questMarkerPreview) hoverId = item->base->id;
            if (hoverId) hoverAnchor = UiState::ActivityAnchor{false, m.id};
        }

        const auto* selected = s.selectedActivity ? Find(items, *s.selectedActivity) : nullptr;
        bool cardHovered = false;
        if (selected) DrawCard(client, s, model, frame, *selected, cardHovered);
        else if (s.selectedActivity) CloseActivityCard(s);

        const double nowMs = NowMs();
        // Previews start when the pointer enters a row or marker (mouseenter), so what it is over while they
        // are blocked still counts as seen: closing a card under the pointer does not preview it again.
        if (!PreviewAllowed(s, model, frame)) {
        } else if (cardHovered && s.cardPreview) {
            s.preview.Keep();
        } else if (hoverId != s.previewHover) {
            if (hoverId) {
                s.preview.Hover(*hoverId, nowMs);
                s.previewAnchor = hoverAnchor;
            } else {
                s.preview.Leave(nowMs);
            }
        }
        s.previewHover = hoverId;
        if (PreviewAllowed(s, model, frame)) {
            const auto visible = s.preview.Visible(nowMs);
            if (visible && Find(items, *visible) && (s.cardPreview || !s.selectedActivity)) {
                if (s.selectedActivity != visible) {
                    s.selectedActivity = visible;
                    s.cardPreview = true;
                    s.expandedQuest = false;
                    s.activityAnchor = s.previewAnchor;
                    const auto* item = Find(items, *visible);
                    if (s.previewAnchor && !s.previewAnchor->list && item->base->kind == "quest")
                        s.questTargets[*visible] = s.previewAnchor->id;
                }
            } else if (!visible && s.cardPreview) {
                CloseActivityCard(s);
            }
        }
    }
}
