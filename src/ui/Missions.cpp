#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "fusionui/Paths.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Panels.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <fstream>
#include <regex>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr ImU32 kBackdrop = IM_COL32(0, 0, 0, 166);
        ImU32 MissionGold() { return fusionui::kit::Accent(); }
        constexpr ImU32 kChoiceFill = IM_COL32(0x22, 0x2B, 0x2F, 0xFF);
        constexpr ImU32 kChoiceOn = IM_COL32(0x39, 0x40, 0x44, 0xFF);
        // The expedition board's orange is fo76's own; the other styles take their gold (the HUD colour).
        ImU32 Orange() { return theme::Fo76() ? IM_COL32(0xB3, 0x4C, 0x00, 0xFF) : theme::Gold(); }
        ImU32 Destination() { return theme::Fo76() ? IM_COL32(0xD9, 0x58, 0x0C, 0xFF) : theme::Gold(); }
        constexpr ImU32 kExpeditionFill = IM_COL32(24, 28, 29, 199);
        // Tales expedition menu buttons: the controller's Missions first, then its StoryQuests.
        constexpr int kExpeditionMissions = 5;

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }
        ImVec4 Vec(ImU32 c) { return ImGui::ColorConvertU32ToFloat4(c); }

        struct Location {
            std::string id, name, description, outline, image;
        };
        struct District {
            std::string id, location, name, description, missionDescription, icon, quest, image;
            double x = .5, y = .5;
        };
        struct Catalog {
            std::vector<Location> locations;
            std::vector<District> districts;
        };

        std::string Str(const nlohmann::json& j, const char* key) {
            const auto it = j.find(key);
            return it != j.end() && it->is_string() ? it->get<std::string>() : std::string();
        }

        // missions/catalog.json (BACUP output): the 3-step Expedition flow exists only when it loads.
        const std::optional<Catalog>& ExpeditionCatalog() {
            static std::optional<Catalog> catalog;
            static bool loaded = false;
            if (loaded) return catalog;
            loaded = true;
            try {
                std::ifstream file(fusionui::PluginAssetDir() / "missions" / "catalog.json");
                if (!file) return catalog;
                const auto j = nlohmann::json::parse(file);
                if (j.value("version", 0) != 1 || !j["locations"].is_array() || !j["districts"].is_array() || j["locations"].empty())
                    return catalog;
                Catalog c;
                for (const auto& l : j["locations"])
                    if (l.is_object()) c.locations.push_back({Str(l, "id"), Str(l, "name"), Str(l, "description"), Str(l, "outline"), Str(l, "image")});
                for (const auto& d : j["districts"])
                    if (d.is_object())
                        c.districts.push_back({Str(d, "id"), Str(d, "location"), Str(d, "name"), Str(d, "description"),
                                               Str(d, "missionDescription"), Str(d, "icon"), Str(d, "quest"), Str(d, "image"),
                                               d.value("x", .5), d.value("y", .5)});
                std::ranges::sort(c.locations, {}, &Location::name);
                if (!c.locations.empty()) catalog = std::move(c);
            } catch (...) {
                catalog.reset();
            }
            return catalog;
        }

        // Only plain names under missions/ load; anything else draws nothing.
        const fusionui::Texture* Picture(MapClient& client, const std::string& path) {
            static const std::regex kSafe{R"(^missions/[a-z0-9-]+\.(dds|png)$)"};
            if (!std::regex_match(path, kSafe)) return nullptr;
            return client.MapTexture(path, false);
        }
        std::string Named(const std::string& name) { return name.empty() ? std::string() : "missions/" + name + ".dds"; }

        void Image(ImDrawList* list, const fusionui::Texture* texture, ImVec2 min, ImVec2 max, bool cover) {
            if (!texture || texture->width <= 0 || texture->height <= 0) return;
            const float boxW = max.x - min.x, boxH = max.y - min.y;
            const float scale = cover ? std::max(boxW / texture->width, boxH / texture->height)
                                      : std::min(boxW / texture->width, boxH / texture->height);
            const float w = texture->width * scale, h = texture->height * scale;
            const ImVec2 c{(min.x + max.x) / 2, (min.y + max.y) / 2};
            if (!cover) {
                list->AddImage(texture->Id(), {c.x - w / 2, c.y - h / 2}, {c.x + w / 2, c.y + h / 2});
                return;
            }
            const float u = boxW / w / 2, v = boxH / h / 2;
            list->AddImage(texture->Id(), min, max, {.5F - u, .5F - v}, {.5F + u, .5F + v});
        }

        void Wrapped(ImFont* font, float size, ImU32 color, const std::string& text) {
            if (text.empty()) return;
            ImGui::PushFont(font, size);
            ImGui::PushTextWrapPos(0);
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopStyleColor();
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }

        const MissionSource* Source(const MapState& model, const std::string& kind) {
            const auto& a = *model.activities;
            const auto* source = kind == "dailyOps" ? &a.dailyOps : kind == "expeditions" ? &a.expeditions : nullptr;
            return source && source->present ? source : nullptr;
        }

        const MissionChoice* Choice(const MissionSource& source, int id) {
            const auto it = std::ranges::find(source.choices, id, &MissionChoice::id);
            return it == source.choices.end() ? nullptr : &*it;
        }

        void Send(UiState& s, const MapState& model, int choice) {
            const auto* data = Source(model, s.missionKind);
            if (!data || !data->ready || model.nuke->active || !Choice(*data, choice)) return;
            Native("fullScreenMapLaunchMission", nlohmann::json{{"kind", s.missionKind}, {"choice", choice}}.dump());
        }

        const MissionChoice* ExpeditionChoice(const MissionSource& source, const District& district) {
            for (const auto& choice : source.choices) {
                std::string quest = choice.quest;
                if (quest.empty() && choice.image.starts_with("missions/expedition-")) {
                    quest = choice.image.substr(20);
                    quest = quest.substr(0, quest.find('.'));
                }
                if (!quest.empty() && quest == district.quest) return &choice;
            }
            return nullptr;
        }

        void Activate(UiState& s, const MapState& model) {
            if (s.missionKind == "expeditions" && ExpeditionCatalog() && s.expeditionPage == "locations") {
                s.expeditionPage = "districts";
                s.expeditionDistrict.clear();
                s.focusMissions = true;
            } else {
                Send(s, model, s.missionChoice);
            }
        }

        bool ChoiceButton(MapClient& client, const char* id, const MissionChoice& choice, bool on, bool enabled, bool expeditions,
                          bool story, float width, float px) {
            const auto& fonts = theme::Fonts();
            const float textSize = Text(story ? 18 : 22);
            const auto* picture = story ? nullptr : Picture(client, choice.image);
            const ImVec2 art = expeditions ? ImVec2{132 * px, 102 * px} : ImVec2{98 * px, 98 * px};
            const float height = story ? 58 * px : std::max(84 * px, picture ? art.y + 24 * px : 0.0F);
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (!enabled) ImGui::BeginDisabled();
            const bool pressed = ImGui::InvisibleButton(id, {width, height}, ImGuiButtonFlags_EnableNav);
            if (!enabled) ImGui::EndDisabled();
            const bool hot = enabled && (on || ImGui::IsItemHovered());
            auto* list = ImGui::GetWindowDrawList();
            const ImVec2 max{at.x + width, at.y + height};
            list->AddRectFilled(at, max, theme::Fill(hot ? kChoiceOn : kChoiceFill, hot));
            list->AddRect(at, max, hot ? MissionGold() : theme::Edge(), 0, 0, 2 * px);
            if (fusionui::kit::ItemNavFocused())
                list->AddRect({at.x - 4 * px, at.y - 4 * px}, {max.x + 4 * px, max.y + 4 * px}, theme::Gold(), 0, 0, 3 * px);
            float textX = at.x + 12 * px;
            if (picture) {
                const ImVec2 min{at.x + 12 * px, at.y + (height - art.y) / 2};
                Image(list, picture, min, {min.x + art.x, min.y + art.y}, expeditions);
                textX = min.x + art.x + 18 * px;
            }
            const float wrap = max.x - 12 * px - textX;
            const ImVec2 size = fonts.regular->CalcTextSizeA(textSize, FLT_MAX, wrap, choice.label.c_str());
            list->AddText(fonts.regular, textSize, {textX, at.y + (height - size.y) / 2}, !enabled ? theme::Disabled : hot ? theme::Ink() : theme::Ink(),
                          choice.label.c_str(), nullptr, wrap);
            return pressed && enabled;
        }

        std::string RewardStatus(const MissionSource& daily) {
            if (!daily.fullRewardReadyAt || !std::isfinite(*daily.fullRewardReadyAt) || *daily.fullRewardReadyAt < 0)
                return i18n::Text("Reward timer unavailable");
            const double now = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
            const auto minutes = static_cast<long long>(std::max(0.0, std::ceil((*daily.fullRewardReadyAt - now) / 60)));
            if (!minutes) return i18n::Text("Full reward available");
            return minutes >= 60 ? i18n::Format("Next full reward in {}h {}m", minutes / 60, minutes % 60)
                                 : i18n::Format("Next full reward in {}m", minutes % 60);
        }

        // True when × was pressed.
        bool Header(const char* title, const std::string& description, const std::string& reward, bool expedition, float px) {
            const auto& fonts = theme::Fonts();
            const float closeSize = 38 * px;
            const float titleWidth = ImGui::GetContentRegionAvail().x - closeSize - 20 * px;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            if (expedition) {
                const float height = 74 * px;
                const ImVec2 win = ImGui::GetWindowPos();
                const ImVec2 barMin{win.x, at.y}, barMax{win.x + ImGui::GetWindowWidth(), at.y + height};
                if (theme::Fo76()) ImGui::GetWindowDrawList()->AddRectFilled(barMin, barMax, Orange());
                else theme::Plate(ImGui::GetWindowDrawList(), barMin, barMax);
                ImGui::PushFont(fonts.bold, Text(60));
                const float lineH = ImGui::GetTextLineHeight();
                ImGui::SetCursorScreenPos({at.x, at.y + std::max(0.0F, (height - lineH) / 2)});
                ImGui::TextColored(Vec(theme::Fo76() ? IM_COL32(0xFF, 0xFF, 0xEF, 0xFF) : theme::OnPlate()), "%s", title);
                ImGui::PopFont();
                ImGui::SetCursorScreenPos({at.x, at.y + std::max(height, lineH) + 24 * px});
            } else {
                ImGui::PushTextWrapPos(at.x + titleWidth);
                ImGui::PushFont(fonts.bold, Text(32));
                ImGui::TextColored(Vec(MissionGold()), "%s", title);
                ImGui::PopFont();
                Wrapped(fonts.regular, Text(18), theme::Ink(), description);
                if (!reward.empty()) Wrapped(fonts.regular, Text(18), MissionGold(), reward);
                ImGui::PopTextWrapPos();
                ImGui::Dummy({0, 20 * px});
            }
            const ImVec2 back = ImGui::GetCursorScreenPos();
            ImGui::SetCursorScreenPos({at.x + titleWidth + 20 * px, at.y + (expedition ? 8 * px : 0)});
            ImGui::PushFont(fonts.regular, Text(27));
            const bool close = panel::Button("\xC3\x97##missionClose", false, px, true, closeSize, closeSize);
            ImGui::PopFont();
            ImGui::SetCursorScreenPos(back);
            return close;
        }

        void DrawDailyOrFlat(MapClient& client, UiState& s, const MapState& model, const MissionSource& data, float px, bool focus) {
            const bool daily = s.missionKind == "dailyOps";
            const auto& fonts = theme::Fonts();
            if (Header((daily ? i18n::Text("Daily Ops") : i18n::Text("Expeditions")).c_str(),
                       !data.ready ? i18n::Text("Mission controls are unavailable.")
                       : daily     ? i18n::Text("Choose an operation. Complete it quickly to earn higher reward ranks.")
                                   : i18n::Text("Choose an expedition or an Atlantic City story assignment."),
                       daily ? RewardStatus(data) : std::string(), false, px)) {
                CloseMissions(s);
                return;
            }
            const float gap = 12 * px;
            const float column = (ImGui::GetContentRegionAvail().x - gap) / 2;
            int cell = 0;
            bool focused = false;
            std::vector<const MissionChoice*> secondary;
            for (const auto& choice : data.choices) {
                if (daily && choice.id >= 4) {
                    secondary.push_back(&choice);
                    continue;
                }
                if (cell % 2) ImGui::SameLine(0, gap);
                else if (cell) ImGui::Dummy({0, gap - ImGui::GetStyle().ItemSpacing.y});
                ++cell;
                ImGui::PushID(choice.id);
                if (ChoiceButton(client, "##choice", choice, choice.id == s.missionChoice, data.ready, !daily, !daily && choice.id >= kExpeditionMissions, column, px))
                    s.missionChoice = choice.id;
                if (focus && !focused) {
                    ImGui::FocusItem();
                    focused = true;
                }
                ImGui::PopID();
            }
            ImGui::Dummy({0, 20 * px});
            ImGui::PushFont(fonts.regular, Text(18));
            for (const auto* choice : secondary) {
                ImGui::PushID(choice->id);
                if (panel::Button(choice->label.c_str(), false, px, data.ready)) Send(s, model, choice->id);
                ImGui::PopID();
                ImGui::SameLine(0, 12 * px);
            }
            ImGui::PopFont();
            const auto* selected = Choice(data, s.missionChoice);
            const std::string start = selected ? i18n::Format("Start: {}", selected->label) : i18n::Text("Start");
            ImGui::PushFont(fonts.regular, Text(22));
            const float width = ImGui::CalcTextSize(start.c_str()).x + 44 * px;
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - width));
            if (panel::Button((start + "###missionStart").c_str(), false, px, data.ready && selected, 0, width)) Send(s, model, s.missionChoice);
            ImGui::PopFont();
        }

        void DrawExpeditions(MapClient& client, UiState& s, const MapState& model, const MissionSource& data, const Catalog& catalog,
                             const fusionui::FrameContext& f, bool focus) {
            const float px = Px(f);
            const auto& fonts = theme::Fonts();
            const auto location = std::ranges::find(catalog.locations, s.expeditionLocation, &Location::id);
            const Location& here = location == catalog.locations.end() ? catalog.locations.front() : *location;
            s.expeditionLocation = here.id;
            const bool locations = s.expeditionPage == "locations", stories = s.expeditionPage == "stories";

            const ImVec2 win = ImGui::GetWindowPos();
            const std::string prompt = locations ? i18n::Text("Select a location") : stories ? i18n::Text("Select an assignment") : i18n::Text("Select a district");
            ImGui::GetForegroundDrawList()->AddText(fonts.bold, Text(28), {win.x, win.y - Text(28) - 28 * px}, theme::Ink(), prompt.c_str());

            if (Header((locations ? i18n::Text("EXPEDITIONS") : here.name).c_str(), {}, {}, true, px)) {
                CloseMissions(s);
                return;
            }

            struct Row {
                std::string id, label, image, summary, destination;
                const MissionChoice* choice = nullptr;
                const District* district = nullptr;
            };
            std::vector<Row> rows;
            if (locations) {
                for (const auto& l : catalog.locations) rows.push_back({l.id, l.name, l.image, l.description, l.name});
            } else if (stories) {
                for (const auto& c : data.choices)
                    if (c.id >= kExpeditionMissions) rows.push_back({std::to_string(c.id), c.label, here.image, {}, i18n::Text("Story assignments"), &c});
            } else {
                for (const auto& d : catalog.districts)
                    if (d.location == here.id) {
                        const auto* choice = ExpeditionChoice(data, d);
                        rows.push_back({d.id, d.name, d.image, choice ? (d.missionDescription.empty() ? d.description : d.missionDescription) : d.description,
                                        d.name, choice, &d});
                    }
            }
            const auto selectedId = locations ? s.expeditionLocation : stories ? std::to_string(s.missionChoice) : s.expeditionDistrict;
            auto current = std::ranges::find(rows, selectedId, &Row::id);
            if (current == rows.end() && !rows.empty()) current = rows.begin();
            const auto select = [&s, locations, stories](const Row& row) {
                if (locations) s.expeditionLocation = row.id;
                else if (!stories) s.expeditionDistrict = row.id;
                s.missionChoice = row.choice ? row.choice->id : -1;
            };
            if (current != rows.end()) select(*current);

            const float heroH = std::min(390 * px, f.width * 0.15F);
            const float fullW = ImGui::GetContentRegionAvail().x;
            const ImVec2 heroAt = ImGui::GetCursorScreenPos();
            auto* list = ImGui::GetWindowDrawList();
            const float artW = fullW * 0.47F;
            list->AddRectFilled(heroAt, {heroAt.x + artW, heroAt.y + heroH}, IM_COL32(0, 0, 0, 38));
            if (current != rows.end()) Image(list, Picture(client, current->image), heroAt, {heroAt.x + artW, heroAt.y + heroH}, true);
            ImGui::SetCursorScreenPos({heroAt.x + artW + 24 * px, heroAt.y});
            ImGui::BeginGroup();
            ImGui::PushTextWrapPos(heroAt.x + fullW);
            if (current != rows.end()) {
                const auto& row = *current;
                const ImVec2 dest = ImGui::GetCursorScreenPos();
                ImGui::PushFont(fonts.bold, Text(26));
                const float destH = ImGui::GetTextLineHeight() + 10 * px;
                const ImU32 band = theme::Fo76() ? IM_COL32(132, 48, 10, 82) : (theme::Gold() & ~IM_COL32_A_MASK) | 82u << IM_COL32_A_SHIFT;
                list->AddRectFilledMultiColor(dest, {heroAt.x + fullW, dest.y + destH}, band, 0, 0, band);
                ImGui::SetCursorScreenPos({dest.x + 10 * px, dest.y + 5 * px});
                ImGui::TextColored(Vec(Destination()), "%s", row.destination.c_str());
                ImGui::PopFont();
                ImGui::Dummy({0, 10 * px});
                if (row.choice) {
                    ImGui::PushFont(fonts.bold, Text(23));
                    ImGui::TextColored(Vec(theme::Ink()), "%s", row.choice->label.c_str());
                    ImGui::SameLine();
                    const std::string type = stories ? i18n::Text("Story") : i18n::Text("Expedition");
                    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ImGui::CalcTextSize(type.c_str()).x);
                    ImGui::TextColored(Vec(theme::Secondary()), "%s", type.c_str());
                    ImGui::PopFont();
                    const ImVec2 rule = ImGui::GetCursorScreenPos();
                    list->AddLine(rule, {heroAt.x + fullW, rule.y}, Orange(), 2 * px);
                    ImGui::Dummy({0, 6 * px});
                }
                if (!stories) Wrapped(fonts.bold, Text(21), theme::Secondary(), row.summary);
                const std::string availability = !data.ready ? i18n::Text("Mission controls are unavailable.")
                                               : !locations && !row.choice ? i18n::Text("No expedition is available here in the installed mission roster.")
                                                                           : "";
                Wrapped(fonts.regular, Text(18), fusionui::kit::Accent(), availability);
            }
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();
            ImGui::SetCursorScreenPos({heroAt.x, std::max(heroAt.y + heroH, ImGui::GetItemRectMax().y) + 28 * px});
            const ImVec2 rule = ImGui::GetCursorScreenPos();
            list->AddLine(rule, {rule.x + fullW, rule.y}, Orange(), 2 * px);
            ImGui::Dummy({0, 18 * px});

            bool focused = false;
            const auto focusFirst = [&focused, focus](bool isCurrent) {
                if (focus && isCurrent && !focused) {
                    ImGui::FocusItem();
                    ImGui::SetNavCursorVisible(true);
                    focused = true;
                }
            };
            if (locations || stories) {
                const float width = fullW * (stories ? 0.74F : 0.48F);
                ImGui::PushFont(fonts.bold, Text(stories ? 22 : 26));
                for (const auto& row : rows) {
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (fullW - width) / 2);
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    const float height = ImGui::GetTextLineHeight() + 14 * px;
                    ImGui::PushID(row.id.c_str());
                    const bool pressed = ImGui::InvisibleButton("##row", {width, height}, ImGuiButtonFlags_EnableNav);
                    const bool on = current != rows.end() && &row == &*current;
                    if (ImGui::IsItemFocused() || (ImGui::IsItemHovered() && ImGui::GetIO().MouseDelta.x + ImGui::GetIO().MouseDelta.y != 0)) select(row);
                    if (pressed) {
                        select(row);
                        if (locations) Activate(s, model);
                    }
                    focusFirst(on);
                    if (on) theme::Plate(list, at, {at.x + width, at.y + height});
                    list->AddText({at.x + 14 * px, at.y + 7 * px}, on ? theme::OnPlate() : theme::Ink(), row.label.c_str());
                    ImGui::PopID();
                    ImGui::Dummy({0, 2 * px - ImGui::GetStyle().ItemSpacing.y});
                }
                ImGui::PopFont();
            } else {
                ImGui::PushFont(fonts.bold, Text(30));
                ImGui::TextColored(Vec(Destination()), "%s", i18n::Text("Districts").c_str());
                ImGui::PopFont();
                const float areaH = std::max(135 * px, f.height * 0.18F);
                const ImVec2 area = ImGui::GetCursorScreenPos();
                if (!here.outline.empty())
                    Image(list, Picture(client, Named(here.outline)), {area.x + fullW * .29F, area.y + areaH * .12F},
                          {area.x + fullW * .71F, area.y + areaH * .88F}, false);
                const float icon = 52 * px;
                ImGui::PushFont(fonts.bold, Text(26));
                for (const auto& row : rows) {
                    const auto& d = *row.district;
                    const ImVec2 c{area.x + fullW * static_cast<float>(std::clamp(d.x * 100, 10.0, 90.0) / 100),
                                   area.y + areaH * static_cast<float>(std::clamp(d.y * 100, 15.0, 85.0) / 100)};
                    ImGui::SetCursorScreenPos({c.x - icon / 2, c.y - icon / 2});
                    ImGui::PushID(row.id.c_str());
                    const bool pressed = ImGui::InvisibleButton("##district", {icon, icon}, ImGuiButtonFlags_EnableNav);
                    const bool on = current != rows.end() && &row == &*current;
                    if (ImGui::IsItemFocused() || (ImGui::IsItemHovered() && ImGui::GetIO().MouseDelta.x + ImGui::GetIO().MouseDelta.y != 0)) select(row);
                    if (pressed) select(row);
                    focusFirst(on);
                    if (const auto* texture = Picture(client, Named(d.icon)))
                        Image(list, texture, {c.x - icon / 2, c.y - icon / 2}, {c.x + icon / 2, c.y + icon / 2}, false);
                    else list->AddCircleFilled(c, icon * .3F, on ? fusionui::kit::Accent() : theme::Ink());
                    const ImVec2 text = ImGui::CalcTextSize(row.label.c_str());
                    const bool left = d.x >= .6;
                    const ImVec2 min{left ? c.x - icon / 2 - 10 * px - text.x - 12 * px : c.x + icon / 2 + 10 * px, c.y - text.y / 2 - 4 * px};
                    const ImVec2 max{min.x + text.x + 12 * px, min.y + text.y + 8 * px};
                    if (on) theme::Plate(list, min, max);
                    else list->AddText({min.x + 7 * px, min.y + 5 * px}, IM_COL32(0, 0, 0, 200), row.label.c_str());
                    list->AddText({min.x + 6 * px, min.y + 4 * px}, on ? theme::OnPlate() : theme::Ink(), row.label.c_str());
                    ImGui::PopID();
                }
                ImGui::PopFont();
                ImGui::SetCursorScreenPos({area.x, area.y + areaH});
                ImGui::Dummy({fullW, 0});
            }

            ImGui::Dummy({0, 20 * px});
            ImGui::PushFont(fonts.regular, Text(18));
            const bool hasStories = std::ranges::any_of(data.choices, [](const MissionChoice& c) { return c.id >= kExpeditionMissions; });
            if (!locations && !stories && here.id == "75ec23" && hasStories) {
                if (panel::Button(i18n::Text("Story assignments").c_str(), false, px)) {
                    s.expeditionPage = "stories";
                    s.focusMissions = true;
                }
                ImGui::SameLine(0, 12 * px);
            }
            if (panel::Button(((locations ? i18n::Text("Exit") : i18n::Text("Back")) + "##missionBack").c_str(), false, px)) BackMission(s);
            ImGui::SameLine(0, 12 * px);
            ImGui::PopFont();
            const bool choiceReady = current != rows.end() && current->choice;
            const std::string start = locations ? i18n::Text("View districts") : stories ? i18n::Text("Start assignment") : i18n::Text("Start expedition");
            ImGui::PushFont(fonts.regular, Text(22));
            const float width = ImGui::CalcTextSize(start.c_str()).x + 44 * px;
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowContentRegionMax().x - width));
            if (panel::Button((start + "###missionStart").c_str(), false, px, data.ready && (locations || choiceReady), 0, width))
                Activate(s, model);
            ImGui::PopFont();
        }
    }

    bool OpenMissions(UiState& s, const MapState& model, const std::string& kind) {
        if (model.nuke->active || !Source(model, kind)) return false;
        CloseGallery(s);
        s.menu.reset();
        s.options = s.activityPanel = s.pinList = s.resultsOpen = false;
        s.pinEdit.reset();
        CloseActivityCard(s);
        s.missionKind = kind;
        s.missionChoice = 0;
        s.expeditionPage = "locations";
        s.focusMissions = true;
        return true;
    }

    void CloseMissions(UiState& s) {
        s.missionKind.clear();
        ImGui::SetWindowFocus(nullptr);
    }

    void BackMission(UiState& s) {
        if (s.missionKind == "expeditions" && ExpeditionCatalog() && s.expeditionPage != "locations") {
            s.expeditionPage = s.expeditionPage == "stories" ? "districts" : "locations";
            s.focusMissions = true;
        } else {
            CloseMissions(s);
        }
    }

    std::string DailyOpsRewardStatus(const MapState& model) {
        return model.activities->dailyOps.present ? RewardStatus(model.activities->dailyOps) : std::string();
    }

    void DrawMissions(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (s.missionKind.empty()) return;
        const auto* data = Source(model, s.missionKind);
        if (!data || model.nuke->active || !s.world) {
            CloseMissions(s);
            return;
        }
        const float px = Px(frame);
        const bool expeditions = s.missionKind == "expeditions" && ExpeditionCatalog();

        // Dims the map and takes its clicks.
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({frame.width, frame.height});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, kBackdrop);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::Begin("##missionBackdrop", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                                        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
        ImGui::PopStyleVar();
        ImGui::End();
        ImGui::PopStyleColor();

        const float width = expeditions ? std::min(1800 * px, frame.width * 0.72F) : std::min(1040 * px, frame.width * 0.88F);
        const float maxHeight = frame.height * (expeditions ? 0.82F : 0.80F);
        ImGui::SetNextWindowPos({frame.width / 2, frame.height / 2}, ImGuiCond_Always, {0.5F, 0.5F});
        ImGui::SetNextWindowSizeConstraints({width, 0}, {width, maxHeight});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, expeditions ? theme::Fill(kExpeditionFill) : theme::WindowFill());
        ImGui::PushStyleColor(ImGuiCol_Border, expeditions ? Orange() : theme::Edge());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, expeditions ? ImVec2{frame.width * 0.02F, 0} : ImVec2{24 * px, 24 * px});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, expeditions ? px : 2 * px);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        const bool open = ImGui::Begin("##missionPanel", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                                                       ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
        if (open) {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            if (!expeditions) theme::Frame();
            ImGui::PushFont(theme::Fonts().regular, Text(18));
            const bool focus = std::exchange(s.focusMissions, false);
            if (focus) ImGui::SetWindowFocus();
            if (expeditions) DrawExpeditions(client, s, model, *data, *ExpeditionCatalog(), frame, focus);
            else DrawDailyOrFlat(client, s, model, *data, px, focus);
            if (expeditions) ImGui::Dummy({0, 20 * px});
            // Enter starts; Tab steps back. D-pad and arrows wrap inside the panel.
            if (!s.missionKind.empty() && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) {
                if (ImGui::IsKeyPressed(ImGuiKey_Tab, false)) BackMission(s);
                else if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) && !GImGui->NavCursorVisible) Activate(s, model);
            }
            ImGui::NavMoveRequestTryWrapping(ImGui::GetCurrentWindow(), ImGuiNavMoveFlags_WrapY);
            ImGui::PopFont();
        }
        ImGui::End();
    }
}
