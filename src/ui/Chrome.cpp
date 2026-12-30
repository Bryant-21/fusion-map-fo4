#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "fusionui/fo4/Hud.h"
#include "ui/Theme.h"
#include "ui/TopographyRenderer.h"
#include "ui/MapClient.h"
#include "ui/CountryMap.h"
#include "ui/NativeDispatch.h"
#include "ui/Shortcuts.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <vector>

// px values scale with the display; text sizes also with the text scale.
namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr ImU32 kOverburdened = IM_COL32(0xFF, 0x89, 0x7E, 255);
        constexpr auto kNoticeTime = std::chrono::seconds(4);
        constexpr ImGuiWindowFlags kBarFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                               ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize |
                                               ImGuiWindowFlags_NoFocusOnAppearing;

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }
        // 100% text matches the old web map, which read 40% larger at 4K than these base sizes.
        constexpr float kTextBase = 1.4F;

        // The style's menu text shadow (theme::TextShadow), as the other Fusion screens draw it.
        void ShadowText(ImDrawList* list, ImFont* font, float size, ImVec2 pos, ImU32 color, const char* text) {
            theme::TextShadow(ImGui::GetIO().DisplaySize.y, static_cast<float>(color >> IM_COL32_A_SHIFT) / 255, [&](ImVec2 offset, ImU32 shade) {
                list->AddText(font, size, {pos.x + offset.x, pos.y + offset.y}, shade, text);
            });
            list->AddText(font, size, pos, color, text);
        }

        std::string Grouped(double value) {
            auto digits = std::to_string(static_cast<long long>(std::floor(value)));
            for (auto i = static_cast<int>(digits.size()) - 3; i > 0; i -= 3) digits.insert(static_cast<std::size_t>(i), ",");
            return digits;
        }

        void CycleLocationGroup(UiState& s, const MapState& model, const char* mode, view::Viewport vp) {
            const auto group = LocationGroup(s, model, mode);
            if (group.empty()) return;
            s.searchMode = mode;
            s.search[0] = '\0';
            int& index = s.searchMode == "favorites" ? s.favoriteIndex : s.workshopIndex;
            index = (index + 1) % static_cast<int>(group.size());
            s.menu.reset();
            CenterAndPulse(s, *group[static_cast<std::size_t>(index)], vp);
            s.resultsOpen = true;
        }

        void CycleObjective(UiState& s, const MapState& model, view::Viewport vp) {
            const auto vis = MakeVisibility(s, model);
            std::vector<const view::Marker*> objectives;
            for (const auto& m : s.markers)
                if (m.kind == view::MarkerKind::Quest && m.tracked && view::IsShown(m, vis)) objectives.push_back(&m);
            if (objectives.empty()) {
                s.objectiveIndex = -1;
                return;
            }
            s.objectiveIndex = (s.objectiveIndex + 1) % static_cast<int>(objectives.size());
            CenterAndPulse(s, *objectives[static_cast<std::size_t>(s.objectiveIndex)], vp);
        }

        bool TwoLineButton(const char* label, const std::string& detail, float smallSize, float height) {
            const auto& fonts = theme::Fonts();
            const float labelSize = ImGui::GetFontSize();
            const ImVec2 top = fonts.regular->CalcTextSizeA(labelSize, FLT_MAX, 0, label);
            const ImVec2 bottom = detail.empty() ? ImVec2{} : fonts.regular->CalcTextSizeA(smallSize, FLT_MAX, 0, detail.c_str());
            const float width = std::max(top.x, bottom.x) + 2 * ImGui::GetStyle().FramePadding.x;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            const bool pressed = theme::Button((std::string("##") + label).c_str(), {width, height});
            const bool gold = ImGui::IsItemHovered() || ImGui::IsItemActive() || fusionui::kit::ItemNavFocused();
            const ImU32 color = gold ? theme::OnPlate() : theme::Ink();
            const float textH = top.y + bottom.y;
            auto* list = ImGui::GetWindowDrawList();
            list->AddText(fonts.regular, labelSize, {at.x + (width - top.x) / 2, at.y + (height - textH) / 2}, color, label);
            if (!detail.empty())
                list->AddText(fonts.regular, smallSize, {at.x + (width - bottom.x) / 2, at.y + (height - textH) / 2 + top.y}, color, detail.c_str());
            return pressed;
        }

        // Drag or left stick moves the atlas; the wheel, the map's zoom keys and the Pip-Boy's right stick zoom it.
        void MoveRegions(MapClient& client, UiState& s, const fusionui::FrameContext& f, ImVec2 middle, bool held, const country::Rect& reach,
                         double closest) {
            const auto& io = ImGui::GetIO();
            const float px = Px(f);
            if (held && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 6 * px)) {
                s.regionsX -= io.MouseDelta.x / s.regionsScale;
                s.regionsY -= io.MouseDelta.y / s.regionsScale;
            }
            const auto stick = [](float v) { return std::abs(v) > 0.2F ? v : 0.0F; };
            if (!client.IsPipboy()) {
                s.regionsX += stick(f.leftStickX) * 1000 * px * f.deltaSeconds / s.regionsScale;
                s.regionsY -= stick(f.leftStickY) * 1000 * px * f.deltaSeconds / s.regionsScale;
            }
            const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            double steps = hovered ? io.MouseWheel : 0;
            for (const char* key : {"MapZoomInPad", "MapZoomIn", "MapZoomInKeypad"}) steps += shortcuts::Pressed(key, true);
            for (const char* key : {"MapZoomOutPad", "MapZoomOut", "MapZoomOutKeypad"}) steps -= shortcuts::Pressed(key, true);
            if (client.IsPipboy()) steps += stick(f.rightStickY) * 8 * f.deltaSeconds;
            if (steps != 0) {
                const double x = hovered ? io.MousePos.x - middle.x : 0, y = hovered ? io.MousePos.y - middle.y : 0;
                const double before = s.regionsScale;
                s.regionsScale = std::clamp(before * std::pow(1.2, steps), std::min(closest, 0.5 * px), 48.0 * px);
                s.regionsX += x / before - x / s.regionsScale;
                s.regionsY += y / before - y / s.regionsScale;
            }
            s.regionsX = std::clamp(s.regionsX, reach.left, reach.right);
            s.regionsY = std::clamp(s.regionsY, reach.top, reach.bottom);
        }

        bool DrawRegions(MapClient& client, UiState& s, const fusionui::FrameContext& f) {
            double left = 0, right = 0, top = 0, bottom = 0;
            int count = 0;
            const WorldState::MapRef* open = nullptr;
            for (const auto& map : s.world->availableMaps) {
                if (IsCountry(map.image)) open = &map;
                if (map.right <= map.left || map.bottom <= map.top) continue;
                ++count;
                left = std::min(left, map.left);
                right = std::max(right, map.right);
                top = std::min(top, map.top);
                bottom = std::max(bottom, map.bottom);
            }
            if (count < 2 && !open) return false;
            ImGui::SameLine();
            ImGui::SetCursorPosY(6 * Px(f));
            ImGui::PushFont(theme::Fonts().bold, Text(18));
            const bool hotkey = !client.IsPipboy() && !s.nukeCandidate && !ImGui::GetIO().WantTextInput &&
                                !s.popupOpenLastFrame && !OpenOverlays(s) && shortcuts::Pressed("MapRegions");
            if (theme::Button(i18n::Text("Regions").c_str(), {89 * Px(f), 42 * Px(f)}, !s.nukeCandidate) || hotkey)
                ImGui::OpenPopup("##regions");
            ImGui::SetNextWindowPos({f.width / 2.f, f.height / 2.f}, ImGuiCond_Always, {.5f, .5f});
            if (ImGui::BeginPopup("##regions", ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                s.regions = true;
                const auto& player = *client.Model().player;
                if (open && player.region) {
                    left = std::min(left, player.region->first - 32);
                    right = std::max(right, player.region->first + 32);
                    top = std::min(top, player.region->second - 32);
                    bottom = std::max(bottom, player.region->second + 32);
                }
                const double whole = std::min(.8 * f.width / (right - left), .79 * f.height / (bottom - top));
                const ImVec2 pane = open ? ImVec2{.8f * f.width, .79f * f.height}
                                         : ImVec2{float((right - left) * whole), float((bottom - top) * whole)};
                if (ImGui::IsWindowAppearing()) {
                    s.regionsX = (left + right) / 2;
                    s.regionsY = (top + bottom) / 2;
                    s.regionsScale = open ? whole * .96 : whole;
                }
                const auto origin = ImGui::GetCursorScreenPos();
                const ImVec2 end{origin.x + pane.x, origin.y + pane.y};
                const AtlasView view{{origin.x + pane.x / 2, origin.y + pane.y / 2}, s.regionsX, s.regionsY, s.regionsScale};
                auto* draw = ImGui::GetWindowDrawList();
                const auto show = [&](const WorldState::MapRef& map) {
                    Native("fullScreenMapCycleWorld", nlohmann::json{{"direction", 0}, {"world", s.world->id}, {"target", map.id}}.dump());
                    ImGui::CloseCurrentPopup();
                };
                const bool dragged = ImGui::IsMouseReleased(ImGuiMouseButton_Left) &&
                                     ImGui::GetIO().MouseDragMaxDistanceSqr[0] > 36 * Px(f) * Px(f);
                ImGui::SetNextItemAllowOverlap();
                if (ImGui::InvisibleButton("##atlas", pane) && !dragged && open) show(*open);
                bool held = ImGui::IsItemActive();
                draw->PushClipRect(origin, end, true);
                DrawCountryMap(client, draw, *s.world, view, origin, end);
                const float icon = std::max(1.f, 1.25f * Px(f));
                ImVec2 at{};
                if (player.region) at = view.Screen(player.region->first, player.region->second);
                for (const auto& map : s.world->availableMaps) {
                    if (map.right <= map.left || map.bottom <= map.top) continue;
                    const auto from = view.Screen(map.left, map.top), to = view.Screen(map.right, map.bottom);
                    const ImVec2 a{std::max(from.x, origin.x), std::max(from.y, origin.y)}, b{std::min(to.x, end.x), std::min(to.y, end.y)};
                    if (b.x - a.x < 1 || b.y - a.y < 1) continue;
                    ImGui::SetCursorScreenPos(a);
                    if (ImGui::InvisibleButton(map.id.c_str(), {b.x - a.x, b.y - a.y}, ImGuiButtonFlags_EnableNav) && !dragged) show(map);
                    held |= ImGui::IsItemActive();
                    if (map.id == s.world->id) ImGui::SetItemDefaultFocus();
                    const bool hovered = ImGui::IsItemHovered() || (ImGui::IsItemFocused() && ImGui::GetIO().NavVisible);
                    const auto accent = fusionui::kit::Accent();
                    draw->AddRect(from, to, hovered || map.id == s.world->id ? accent : IM_COL32(175, 185, 176, 220), 0, 0, hovered ? 3.f : 1.5f);
                    const auto size = ImGui::CalcTextSize(map.title.c_str());
                    const auto fit = std::min({1.f, (b.x - a.x - 8) / std::max(1.f, size.x),
                                               (b.y - a.y - 6) / std::max(1.f, size.y)});
                    if (fit < .55f) {
                        if (hovered) ImGui::SetTooltip("%s", map.title.c_str());
                        continue;
                    }
                    ImVec2 pos{(a.x + b.x - size.x * fit) / 2, (a.y + b.y - size.y * fit) / 2};
                    if (player.region && std::abs(at.x - (a.x + b.x) / 2) < size.x * fit / 2 + 18 * icon &&
                        std::abs(at.y - (a.y + b.y) / 2) < size.y * fit / 2 + 18 * icon)
                        pos.y = at.y < (a.y + b.y) / 2 ? at.y + 18 * icon : at.y - 18 * icon - size.y * fit;
                    draw->AddRectFilled({pos.x - 4, pos.y - 3}, {pos.x + size.x * fit + 4, pos.y + size.y * fit + 3}, IM_COL32(5, 12, 15, 235));
                    draw->AddText(ImGui::GetFont(), ImGui::GetFontSize() * fit, pos, hovered || map.id == s.world->id ? accent : IM_COL32_WHITE, map.title.c_str());
                }
                if (player.region) DrawPlayerIcon(draw, at, player.deg, MakePaletteContext(s, client.Model()).pip, icon);
                draw->PopClipRect();
                constexpr double kReach = 512;
                const country::Rect reach{open ? left - kReach : left, open ? top - kReach : top, open ? right + kReach : right,
                                          open ? bottom + kReach : bottom};
                MoveRegions(client, s, f, view.at, held, reach, whole);
                ImGui::EndPopup();
            }
            ImGui::PopFont();
            return true;
        }

        // Returns where the status line goes (under the region picker).
        ImVec2 DrawHeader(MapClient& client, UiState& s, const MapState& model, const fusionui::FrameContext& f, bool pipboy) {
            const float px = Px(f);
            const auto& fonts = theme::Fonts();
            const auto& maps = s.world->availableMaps;
            const bool switcher = WorldSwitcherShown(model);
            const bool canCycle = maps.size() >= 2 && !s.nukeCandidate;

            ImGui::SetNextWindowPos({40 * px, 28 * px});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::WindowFill());
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * px, 6 * px});
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {12 * px, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
            if (ImGui::Begin("##worldPicker", nullptr, kBarFlags)) {
                theme::Frame();
                const ImVec2 arrow{42 * px, 42 * px};
                ImGui::PushFont(fonts.bold, Text(26));
                // A controller shows LT / RT instead of the chevrons, except on the Pip-Boy, which uses LT / RT for
                // its pages.
                const bool floors = model.interiorView && model.floors.count > 1;  // the triggers change floor
                const bool pad = fusionui::kit::ActiveDevice() == FUSIONUI_DEVICE_GAMEPAD && !pipboy && !floors;
                const auto prevPad = pipboy || floors ? fusionui::kit::kNoPad : shortcuts::PadGlyph("MapPreviousPad");
                const auto nextPad = pipboy || floors ? fusionui::kit::kNoPad : shortcuts::PadGlyph("MapNextPad");
                if (!switcher) ImGui::Dummy({0, arrow.y});
                else if (theme::Button(pad ? "##prev" : "\xE2\x80\xB9##prev", arrow, canCycle, prevPad)) CycleWorld(s, model, -1);
                ImGui::PopFont();
                ImGui::SameLine(0, switcher ? -1.0F : 0.0F);
                ImGui::PushFont(fonts.bold, Text(30));
                // The slots are as wide as their widest possible text, so cycling never moves the arrows or the box edge.
                float titleWidth = ImGui::CalcTextSize(s.world->title.c_str()).x;
                float titleSlot = titleWidth;
                if (switcher)
                    for (const auto& map : maps) titleSlot = std::max(titleSlot, ImGui::CalcTextSize(map.title.c_str()).x);
                if (titleSlot > 252 * px && std::ranges::any_of(maps, [](const auto& m) { return m.right > m.left; })) {
                    ImGui::PopFont();
                    ImGui::PushFont(fonts.bold, Text(30) * 252 * px / titleSlot);
                    titleWidth = ImGui::CalcTextSize(s.world->title.c_str()).x;
                    titleSlot = 252 * px;
                }
                titleSlot = std::ceil(titleSlot);
                const float titleX = ImGui::GetCursorPosX();
                ImGui::SetCursorPosX(titleX + std::floor((titleSlot - titleWidth) / 2));
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + (arrow.y - ImGui::GetTextLineHeight()) / 2);
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent()), "%s", theme::Caption(s.world->title).c_str());
                ImGui::PopFont();
                if (switcher) {
                    ImGui::SameLine(titleX + titleSlot + ImGui::GetStyle().ItemSpacing.x);
                    ImGui::SetCursorPosY(6 * px);
                    ImGui::PushFont(fonts.bold, Text(26));
                    if (theme::Button(pad ? "##next" : "\xE2\x80\xBA##next", arrow, canCycle, nextPad)) CycleWorld(s, model, 1);
                    ImGui::PopFont();
                }
                s.regions = false;
                const bool regions = !model.interiorView && DrawRegions(client, s, f);
                if (switcher && !regions && maps.size() > 1) {
                    ImGui::SameLine();
                    ImGui::PushFont(fonts.regular, Text(17));
                    float counterSlot = 0;
                    for (std::size_t n = 1; n <= maps.size(); ++n)
                        counterSlot = std::max(counterSlot, ImGui::CalcTextSize(std::format("{} / {}", n, maps.size()).c_str()).x);
                    counterSlot = std::ceil(counterSlot);
                    const float counterX = ImGui::GetCursorPosX();
                    ImGui::Dummy({counterSlot, arrow.y});
                    for (std::size_t i = 0; i < maps.size(); ++i) {
                        if (maps[i].id != s.world->id) continue;
                        const auto counter = std::format("{} / {}", i + 1, maps.size());
                        // Right-aligned: only the first number changes, "/ 19" stays pinned.
                        ImGui::SameLine(counterX + std::floor(counterSlot - ImGui::CalcTextSize(counter.c_str()).x));
                        ImGui::SetCursorPosY(6 * px + (arrow.y - ImGui::GetTextLineHeight()) / 2);
                        ImGui::TextUnformatted(counter.c_str());
                    }
                    ImGui::PopFont();
                }
            }
            const float pickerRight = ImGui::GetWindowPos().x + ImGui::GetWindowWidth();
            const ImVec2 statusAnchor{ImGui::GetWindowPos().x, ImGui::GetWindowPos().y + ImGui::GetWindowHeight() + 5 * px};
            ImGui::End();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor();

            if (!model.nuke->active && !DestinationPickActive(model)) {
                const float searchHeight = 38 * px;
                const float available = f.width - pickerRight - (pipboy ? 52 : 114) * px;
                const float searchWidth = std::clamp(available, 175 * px, 380 * px);
                ImGui::SetNextWindowPos({f.width - 40 * px, 28 * px}, ImGuiCond_Always, {1, 0});
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {24 * px, 0});
                if (ImGui::Begin("##hudRight", nullptr, kBarFlags | ImGuiWindowFlags_NoBackground)) {
                    const float toolsWidth = theme::Fo76() && searchWidth >= 380 * px ? 0 : 3 * 25 * px + 18 * px;
                    const auto hint = i18n::Text("Search locations, quests, NPCs\xE2\x80\xA6");
                    const float hintWidth = fonts.regular->CalcTextSizeA(Text(18), FLT_MAX, 0, hint.c_str()).x;
                    const float room = searchWidth - toolsWidth - 20 * px;
                    ImGui::PushFont(fonts.regular, Text(18) * std::clamp(room / std::max(1.f, hintWidth), 0.7f, 1.f));
                    ImGui::PushStyleColor(ImGuiCol_FrameBg, theme::PanelFill());
                    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {10 * px, (searchHeight - ImGui::GetTextLineHeight()) / 2});
                    if (toolsWidth > 0) {
                        const ImVec2 box = ImGui::GetCursorScreenPos();
                        ImGui::GetWindowDrawList()->AddRectFilled({box.x + searchWidth - toolsWidth, box.y}, {box.x + searchWidth, box.y + searchHeight},
                                                                  theme::PanelFill());
                    }
                    ImGui::SetNextItemWidth(searchWidth - toolsWidth);
                    // Esc closes the results and keeps the query (ImGui would revert the edit); the back handler does the rest.
                    if (ImGui::GetActiveID() == ImGui::GetID("##search") && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::ClearActiveID();
                    ImGui::SetNextItemAllowOverlap();  // the box's buttons sit on top of the box and must win the click
                    const bool enter = ImGui::InputTextWithHint("##search", hint.c_str(), s.search, sizeof(s.search),
                                                                ImGuiInputTextFlags_EnterReturnsTrue);
                    const bool hasQuery = std::string_view(s.search).find_first_not_of(" \t") != std::string_view::npos;
                    if (ImGui::IsItemEdited()) {
                        s.searchMode.clear();
                        s.resultsOpen = true;
                        s.resultCursor = -1;
                    }
                    if (ImGui::IsItemActivated() && hasQuery) s.resultsOpen = true;
                    if (enter) s.pickResult = s.resultsOpen;
                    // ↑/↓ walk the results while the box keeps focus, so typing still filters.
                    if (ImGui::IsItemActive()) {
                        const int step = ImGui::IsKeyPressed(ImGuiKey_DownArrow) ? 1 : ImGui::IsKeyPressed(ImGuiKey_UpArrow) ? -1 : 0;
                        if (step) {
                            s.resultsOpen = true;
                            s.resultStep += step;
                        }
                    }
                    s.resultsX = ImGui::GetItemRectMin().x;
                    s.resultsY = ImGui::GetItemRectMin().y + 40 * px;
                    ImGui::PopStyleVar();
                    ImGui::PopStyleColor();
                    ImGui::PopFont();
                    const ImVec2 boxMax{ImGui::GetItemRectMax().x + toolsWidth, ImGui::GetItemRectMax().y};

                    const ImVec2 tool{25 * px, 24 * px};
                    const auto vp = ViewportOf(f);
                    const auto favorites = LocationGroup(s, model, "favorites").size();
                    const auto workshops = LocationGroup(s, model, "workshops").size();
                    const ImVec2 back = ImGui::GetCursorScreenPos();
                    ImGui::SetCursorScreenPos({boxMax.x - 3 * tool.x - 14 * px, boxMax.y - searchHeight + 7 * px});
                    if (theme::Button("##locations", tool)) ToggleLocations(s, f.device == fusionui::Device::Gamepad);
                    ImGui::SetItemTooltip("%s", i18n::Text("Location list").c_str());
                    {
                        const ImVec2 at = ImGui::GetItemRectMin();
                        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemActive() || fusionui::kit::ItemNavFocused();
                        for (const float y : {7.0F, 12.0F, 17.0F})
                            ImGui::GetWindowDrawList()->AddRectFilled({at.x + 5 * px, at.y + (y - 1) * px}, {at.x + 20 * px, at.y + (y + 1) * px},
                                                                      hot ? theme::OnPlate() : theme::Ink());
                    }
                    ImGui::SameLine(0, 4 * px);
                    if (theme::Button("\xE2\x98\x85##favorites", tool, favorites > 0)) CycleLocationGroup(s, model, "favorites", vp);
                    ImGui::SameLine(0, 4 * px);
                    if (theme::Button((i18n::Text("WS") + "##workshops").c_str(), tool, workshops > 0)) CycleLocationGroup(s, model, "workshops", vp);
                    ImGui::SetCursorScreenPos(back);
                    // The Pip-Boy closes itself.
                    if (!pipboy) {
                        ImGui::SameLine(0, 24 * px);
                        ImGui::SetCursorScreenPos({ImGui::GetCursorScreenPos().x, boxMax.y - searchHeight});
                        const ImVec2 closeMin = ImGui::GetCursorScreenPos();
                        const ImVec2 closeMax{closeMin.x + searchHeight, closeMin.y + searchHeight};
                        ImGui::GetWindowDrawList()->AddRectFilled(closeMin, closeMax, theme::PanelFill());
                        ImGui::PushFont(fonts.regular, Text(27));
                        if (theme::Button("\xC3\x97##close", {searchHeight, searchHeight})) Native("fullScreenMapClose");
                        ImGui::PopFont();
                        ImGui::GetWindowDrawList()->AddRect(closeMin, closeMax, theme::Edge());
                    }
                }
                ImGui::End();
                ImGui::PopStyleVar(2);
            }
            return statusAnchor;
        }

        // "OCT 23, 2287 · 09:41"
        void DrawDate(ImDrawList* list, const MapState& model, ImVec2 at) {
            const auto& status = *model.status;
            if (!status.hasCalendar || status.month < 0 || status.month >= 12) return;
            static constexpr std::array<const char*, 12> kMonths{"JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                                                                 "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
            const auto date = std::format("{} {}, {} \xC2\xB7 {}", i18n::Text(kMonths[static_cast<std::size_t>(status.month)]),
                                          status.day, status.year, view::ClockText(status.hour, status.minute, model.preferences->twelveHourClock));
            const auto shown = theme::Caption(date);
            ShadowText(list, theme::Fonts().regular, Text(18), at, theme::Ink(), shown.c_str());
        }

        // Returns the top of the block, which the reputation panel sits on.
        float DrawResources(ImDrawList* list, const MapClient& client, const MapState& model, const fusionui::FrameContext& f, float reputationHeight) {
            const float px = Px(f);
            const auto& status = *model.status;
            const auto& fonts = theme::Fonts();
            struct Row {
                std::string icon;
                std::string label;
                std::string value;
                ImU32 color;
                float size = 1;  // of the value's text
            };
            std::vector<Row> rows;
            if (model.preferences->characterInfo) {
                if (status.level > 0) rows.push_back({"fo4.hud.star", i18n::Text("LEVEL"), Grouped(status.level), theme::Ink()});
                if (status.health >= 0 && status.maxHealth > 0)
                    rows.push_back({"fo4.hud.heart", i18n::Text("HEALTH"), Grouped(status.health) + " / " + Grouped(status.maxHealth), theme::Ink()});
                if (!status.weapon.empty()) {
                    // The widest row places the column, so a long name shrinks, then is cut.
                    Row row{"fo4.pipboy.weapon_pistol", i18n::Text("WEAPON"), status.weapon, theme::Ink()};
                    const float room = 340 * px, full = Text(28);
                    const auto width = [&] { return fonts.bold->CalcTextSizeA(full, FLT_MAX, 0, row.value.c_str()).x; };
                    row.size = std::clamp(room / std::max(1.0F, width()), 0.6F, 1.0F);
                    if (width() * row.size > room + 1) {
                        std::string name = row.value;
                        while (!name.empty() && width() * row.size > room + 1) {
                            while (name.size() > 1 && (name.back() & 0xC0) == 0x80) name.pop_back();
                            name.pop_back();
                            row.value = name + "\xE2\x80\xA6";
                        }
                    }
                    rows.push_back(std::move(row));
                }
            }
            if (status.weight >= 0 && status.maxWeight >= 0)
                rows.push_back({"ui_weight", i18n::Text("CARRY WEIGHT"), Grouped(status.weight) + " / " + Grouped(status.maxWeight),
                                status.weight > status.maxWeight ? theme::WarningInk(kOverburdened) : theme::Ink()});
            if (status.caps >= 0) rows.push_back({"ui_caps", i18n::Text("CAPS"), Grouped(status.caps), theme::Ink()});
            if (status.scrip >= 0) rows.push_back({"ui_scrip", i18n::Text("LEGENDARY SCRIP"), Grouped(status.scrip), theme::Ink()});
            if (model.world && !model.world->id.starts_with("interior:")) {
                view::VisibilityContext vis;
                vis.discovery = model.discovery.get();
                const auto progress = view::CountCollection(model.world->markers, vis, *model.cleared);
                if (progress.markers > 0)
                    rows.push_back({client.MarkerKey("fo4_Landmark"), i18n::Text("LOCATIONS DISCOVERED"),
                                    std::format("{} / {}", progress.discovered, progress.markers), theme::Ink()});
                if (progress.clearable > 0)
                    rows.push_back({client.MarkerKey("fo4_Cave"), i18n::Text("LOCATIONS CLEARED"),
                                    std::format("{} / {}", progress.cleared, progress.clearable), theme::Ink()});
            }

            // A short screen shrinks the block to stay, with the reputation panel above it, under the header.
            const float count = static_cast<float>(rows.size());
            const float block = std::max(44 * px, Text(13) * 1.2F + Text(28) * 1.05F) * count + 12 * px * (count - 1);
            const float fit = std::clamp((f.height - BottomBarHeight() - 142 * px - (reputationHeight > 0 ? reputationHeight + 16 * px : 0)) / std::max(1.0F, block), 0.4F, 1.0F);
            const float icon = 44 * px * fit, gap = 12 * px * fit, labelSize = Text(13) * fit, valueSize = Text(28) * fit;
            const float rowHeight = std::max(icon, labelSize * 1.2F + valueSize * 1.05F);
            float y = f.height - BottomBarHeight() - 22 * px - rowHeight * static_cast<float>(rows.size()) - gap * static_cast<float>(rows.size() - 1);
            const float top = rows.empty() ? f.height - BottomBarHeight() - 22 * px : y;
            // One column: the widest row sets where every icon and text block starts.
            float textWidth = 0;
            for (const auto& row : rows) {
                textWidth = std::max({textWidth, fonts.bold->CalcTextSizeA(valueSize * row.size, FLT_MAX, 0, row.value.c_str()).x,
                                      fonts.regular->CalcTextSizeA(labelSize, FLT_MAX, 0, theme::Caption(row.label).c_str()).x});
            }
            const float textX = f.width - 40 * px - textWidth;
            const float iconX = textX - gap - icon;
            for (const auto& row : rows) {
                const fusionui::Palette4 tint{row.color, row.color, row.color, row.color};
                fusionui::icons::Draw(list, row.icon, {iconX + icon / 2, y + rowHeight / 2}, icon, tint);
                const float textTop = y + (rowHeight - labelSize * 1.2F - valueSize * 1.05F) / 2;
                ShadowText(list, fonts.regular, labelSize, {textX, textTop}, theme::Ink(), theme::Caption(row.label).c_str());
                ShadowText(list, fonts.bold, valueSize * row.size, {textX, textTop + labelSize * 1.2F + valueSize * (1 - row.size) / 2}, row.color, row.value.c_str());
                y += rowHeight + gap;
            }
            return top;
        }

        // The Pip-Boy's bracketed button hints, centred over the footer like the Pip-Boy's own hint bar. That bar,
        // under the map, keeps the Pip-Boy's buttons (local map, pages).
        void DrawPipboyHints(const UiState& s, const fusionui::FrameContext& f, float footerTop) {
            using fusionui::fo4::Hint;
            std::vector<Hint> hints;
            // Options takes the map's shortcuts while it is open. Drag-to-pan and the footer's Player button
            // need no hint; the bar has to fit beside the quest panel.
            const auto click = i18n::Text("Click"), scroll = i18n::Text("Scroll"), select = i18n::Text("Select"),
                       placeMarker = i18n::Text("Place Marker"), zoom = i18n::Text("Zoom"), options = i18n::Text("Options"),
                       back = i18n::Text("Back");
            if (s.options) hints.push_back({FUSIONUI_PAD_A, click.c_str(), select.c_str()});
            else {
                hints.push_back({FUSIONUI_PAD_A, click.c_str(), s.hover ? select.c_str() : placeMarker.c_str()});
                hints.push_back({FUSIONUI_PAD_RS, scroll.c_str(), zoom.c_str()});
            }
            const auto optionsKey = shortcuts::KeyText("MapOptions");
            hints.push_back({shortcuts::Pad("MapOptionsPad"), optionsKey.c_str(), options.c_str()});
            if (s.pipboyInput.back) hints.push_back({shortcuts::Pad("MapBackPad"), "Esc", back.c_str()});
            // Stage units under the footer's text scale.
            const float k = 0.75F * fusionui::kit::TextScale();
            fusionui::fo4::HintBarStyle style;
            // Centred in the space the panels docked bottom-left, above the footer, leave.
            float left = 0.0F;
            for (const char* name : {"##activityPanel", "##mapOptions", "##pinList", "##trailControls"}) {
                const auto* panel = ImGui::FindWindowByName(name);
                if (panel && panel->WasActive) left = std::max(left, panel->Pos.x + panel->Size.x);
            }
            style.centerX = (left + f.width) / 2 / k;
            fusionui::fo4::hud::Begin("##pipboyHints", {f.width / k, f.height / k});
            // HUD layers start behind every window; these hints go over the footer.
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            fusionui::fo4::HintBar(hints, footerTop / k - style.height - 10.0F, style);
            fusionui::fo4::hud::End();
        }

        void DrawFooter(UiState& s, const MapState& model, const fusionui::FrameContext& f, bool pipboy) {
            const float px = Px(f);
            const auto vp = ViewportOf(f);
            const auto& fonts = theme::Fonts();
            const float height = BottomBarHeight(), padY = Text(12), fit = s.footerFit;
            // Whole-pixel top, and a little past the screen bottom, so no sliver of map shows under the bar.
            const float top = std::floor(f.height - height);
            ImGui::SetNextWindowPos({0, top});
            ImGui::SetNextWindowSize({f.width, f.height - top + 2});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::PanelFill());
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {40 * px, padY});
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {12 * px * fit, 0});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
            if (ImGui::Begin("##bottomBar", nullptr, kBarFlags & ~ImGuiWindowFlags_AlwaysAutoResize)) {
                auto* list = ImGui::GetWindowDrawList();
                list->AddLine({0, top}, {f.width, top}, theme::Edge());
                ImGui::PushFont(fonts.regular, Text(18) * fit);
                const ImVec2 size{0, height - 2 * padY};
                const bool nuke = model.nuke->active, frozen = nuke && s.nukeCandidate.has_value();
                const bool picking = DestinationPickActive(model);
                const auto focusFirst = [&s] {
                    if (!s.focusBottomBar) return;
                    ImGui::FocusItem();
                    ImGui::SetNavCursorVisible(true);
                    s.focusBottomBar = false;
                };
                if (!nuke && !picking) {
                    const bool appalachia = s.world->worldspace == "Appalachia";
                    const auto eventCount = std::count_if(model.activities->entries.begin(), model.activities->entries.end(),
                                                          [](const ActivityEntry& e) { return e.base.kind == "event"; });
                    const auto zoneCount = std::count_if(model.overlays->zones.begin(), model.overlays->zones.end(),
                                                         [&](const auto& zone) { return ValidMapPoint(s, zone.px, zone.py); });
                    const auto activityLabel = appalachia || zoneCount ? i18n::Format("WORLD ACTIVITY  {}", eventCount + zoneCount) + "###activity"
                                                                      : i18n::Text("QUESTS") + "###activity";
                    ImGui::PushFont(fonts.bold, 0.0F);
                    const bool toggleActivities = theme::Button(activityLabel.c_str(), size, true, pipboy ? fusionui::kit::kNoPad : shortcuts::PadGlyph("MapActivitiesPad"));
                    ImGui::PopFont();
                    if (toggleActivities) ToggleActivities(s, model);
                    focusFirst();
                    ImGui::SameLine();
                    if (model.interiorAvailable) {
                        if (theme::Button((model.interiorView ? i18n::Text("World Map") : i18n::Text("Interior Map")).c_str(), size)) Native("fullScreenMapToggleInterior");
                        ImGui::SameLine();
                    }
                    if (model.interiorView && model.floors.count > 1) {
                        const auto& [count, shown] = model.floors;
                        if (theme::Button("\xE2\x86\x93##floorDown", {0, size.y}, shown != 0, shortcuts::PadGlyph("MapPreviousPad"))) StepFloor(model, "down");
                        ImGui::SameLine();
                        const auto label = (shown < 0 ? i18n::Text("All floors") : i18n::Format("Floor {} of {}", shown + 1, count)) + "###floors";
                        if (theme::Button(label.c_str(), size)) StepFloor(model, "all");
                        ImGui::SameLine();
                        if (theme::Button("\xE2\x86\x91##floorUp", {0, size.y}, shown != count - 1, shortcuts::PadGlyph("MapNextPad"))) StepFloor(model, "up");
                        ImGui::SameLine();
                    }
                    if (theme::Button(i18n::Text("Workshops").c_str(), size)) ToggleWorkshops(s);
                    ImGui::SameLine();
                    if (theme::Button(i18n::Text("Pins").c_str(), size)) {
                        s.pinList = !s.pinList;
                        s.pinEdit.reset();
                        s.options = s.activityPanel = false;
                    }
                    ImGui::SameLine();
                    if (model.activities->dailyOps.present) {
                        if (TwoLineButton(i18n::Text("Daily Ops").c_str(), DailyOpsRewardStatus(model), Text(12) * fit, size.y)) OpenMissions(s, model, "dailyOps");
                        ImGui::SameLine();
                    }
                    if (model.activities->expeditions.present) {
                        if (theme::Button(i18n::Text("Expeditions").c_str(), size)) OpenMissions(s, model, "expeditions");
                        ImGui::SameLine();
                    }
                    if (model.activities->challengesAvailable) {
                        if (TwoLineButton(i18n::Text("Challenges").c_str(), model.activities->challengesSummary, Text(14) * fit, size.y)) Native("fullScreenMapChallenges");
                        ImGui::SameLine();
                    }
                    if (s.galleryAvailable) {
                        if (theme::Button(i18n::Text("Photo Gallery").c_str(), size)) OpenGallery(s, model);
                        ImGui::SameLine();
                        if (!pipboy) {
                            if (theme::Button(i18n::Text("Photo Mode").c_str(), size)) OpenPhotoMode(s, model);
                            ImGui::SameLine();
                        }
                    }
                    if (theme::Button(i18n::Text("Map Options").c_str(), size, true, shortcuts::PadGlyph("MapOptionsPad"))) ToggleOptions(s);
                    ImGui::SameLine();
                }
                if (theme::Button(i18n::Text("Player").c_str(), size, model.player->show && !frozen, shortcuts::PadGlyph("MapCenterPad")))
                    CenterPlayer(s, model, vp);
                if (nuke || picking) focusFirst();
                ImGui::SameLine();
                if (!nuke && !picking) {
                    const auto vis = MakeVisibility(s, model);
                    const bool hasObjective = std::any_of(s.markers.begin(), s.markers.end(), [&](const view::Marker& m) {
                        return m.kind == view::MarkerKind::Quest && m.tracked && view::IsShown(m, vis);
                    });
                    if (theme::Button(i18n::Text("Objective").c_str(), size, hasObjective)) CycleObjective(s, model, vp);
                    ImGui::SameLine();
                }
                // The Pip-Boy zooms with the right stick and keeps LB / RB.
                const auto zoomOutPad = pipboy ? fusionui::kit::kNoPad : shortcuts::PadGlyph("MapZoomOutPad");
                const auto zoomInPad = pipboy ? fusionui::kit::kNoPad : shortcuts::PadGlyph("MapZoomInPad");
                if (theme::Button("\xE2\x88\x92##zoomout", {size.y * fit, size.y}, !frozen, zoomOutPad))
                    view::ZoomAt(s.view, 1 / 1.3, vp.width / 2, vp.height / 2, vp, s.world->mapW, s.world->mapH);
                ImGui::SameLine();
                if (theme::Button("+##zoomin", {size.y * fit, size.y}, !frozen, zoomInPad))
                    view::ZoomAt(s.view, 1.3, vp.width / 2, vp.height / 2, vp, s.world->mapW, s.world->mapH);
                const float buttonsRight = ImGui::GetItemRectMax().x;

                using P = fusionui::kit::Prompt;
                const auto device = fusionui::kit::ActiveDevice();
                ImGui::PushFont(fonts.regular, Text(16) * fit);
                const ImVec2 anchor{f.width - 40 * px, f.height - (height - ImGui::GetTextLineHeight()) / 2};
                const bool pad = device == FUSIONUI_DEVICE_GAMEPAD;
                float promptsWidth = 0;
                const auto promptBar = [&](std::span<const P> prompts) {
                    fusionui::kit::PromptBar(prompts, device, anchor);
                    promptsWidth = fusionui::kit::PromptBarWidth(prompts, device);
                };
                if (pipboy) {
                    // DrawPipboyHints replaces these prompts.
                } else if (picking) {
                    const auto place = i18n::Text("Place destination"), cancel = i18n::Text("Cancel");
                    const std::array prompts{P{FUSIONUI_PAD_A, "Click", place.c_str()}, P{shortcuts::Pad("MapBackPad"), "Esc", cancel.c_str()}};
                    fusionui::kit::PromptBar(prompts, device, anchor);
                } else if (nuke) {
                    const bool chosen = s.nukeCandidate.has_value();
                    const auto primary = chosen ? i18n::Text("Confirm target") : i18n::Text("Select target");
                    const auto secondary = chosen ? i18n::Text("Choose again") : i18n::Text("Cancel");
                    const std::array aim{P{FUSIONUI_PAD_A, chosen ? "Enter" : "Click", primary.c_str()},
                                         P{shortcuts::Pad("MapBackPad"), "Esc", secondary.c_str()}};
                    promptBar(aim);
                } else if (pad) {
                    const auto select = i18n::Text("Select"), back = i18n::Text("Back"), cursor = i18n::Text("Cursor"),
                               pan = i18n::Text("Pan"), navigate = i18n::Text("Navigate");
                    const std::array gamepad{P{FUSIONUI_PAD_A, "", select.c_str()}, P{shortcuts::Pad("MapBackPad"), "", back.c_str()},
                                             P{FUSIONUI_PAD_RS, "", cursor.c_str()}, P{FUSIONUI_PAD_LS, "", pan.c_str()},
                                             P{FUSIONUI_PAD_DPAD_UP, "", navigate.c_str()}};
                    promptBar(gamepad);
                } else {
                    const auto drag = i18n::Text("Drag"), pan = i18n::Text("Pan"), scroll = i18n::Text("Scroll"),
                               zoom = i18n::Text("Zoom"), maps = i18n::Text("Maps"), back = i18n::Text("Back");
                    std::vector keyboard{P{fusionui::kit::kNoPad, drag.c_str(), pan.c_str()},
                                         P{fusionui::kit::kNoPad, scroll.c_str(), zoom.c_str()}};
                    if (WorldSwitcherShown(model)) keyboard.push_back({fusionui::kit::kNoPad, "\xE2\x86\x90 \xE2\x86\x92", maps.c_str()});
                    keyboard.push_back({fusionui::kit::kNoPad, "Esc", back.c_str()});
                    promptBar(keyboard);
                }
                // The row never wraps: on a narrow screen (1280x800, 4:3) it shrinks until the buttons and prompts fit.
                const float room = anchor.x - 40 * px, used = buttonsRight - 40 * px + (promptsWidth > 0 ? 22 * px + promptsWidth : 0);
                s.footerFit = style::FooterFit(fit, room, used, Text(12));
                ImGui::PopFont();
                ImGui::PopFont();
            }
            ImGui::End();
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor();
            if (pipboy) DrawPipboyHints(s, f, top);
        }

        void DrawNotice(UiState& s, const fusionui::FrameContext& f) {
            for (auto& notice : MapModel::Get().TakeNotices()) ShowNotice(s, std::move(notice));
            if (s.notice.empty() || Clock::now() >= s.noticeUntil) return;
            const float px = Px(f);
            ImGui::SetNextWindowPos({f.width / 2, 90 * px}, ImGuiCond_Always, {0.5F, 0});
            ImGui::SetNextWindowSizeConstraints({0, 0}, {f.width * 0.6F, FLT_MAX});
            ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::WindowFill());
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {24 * px, 14 * px});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
            if (ImGui::Begin("##mapNotice", nullptr, kBarFlags | ImGuiWindowFlags_NoInputs)) {
                theme::Frame();
                ImGui::PushFont(theme::Fonts().regular, Text(22));
                ImGui::PushTextWrapPos(f.width * 0.6F - 48 * px);
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent()), "%s", s.notice.c_str());
                ImGui::PopTextWrapPos();
                ImGui::PopFont();
            }
            ImGui::End();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor();
        }
    }

    void ShowNotice(UiState& s, std::string text) {
        s.notice = std::move(text);
        s.noticeUntil = Clock::now() + kNoticeTime;
    }

    float BottomBarHeight() { return Text(66); }

    void StepFloor(const MapState& model, const char* step) {
        if (model.interiorView && model.floors.count > 1) Native("fullScreenMapFloor", step);
    }

    bool WorldSwitcherShown(const MapState& model) {
        return model.preferences->worldSwitcher || model.nuke->active || DestinationPickActive(model);
    }

    void CycleWorld(const UiState& s, const MapState& model, int direction) {
        if (!WorldSwitcherShown(model) || s.nukeCandidate || s.world->availableMaps.size() < 2) return;
        Native("fullScreenMapCycleWorld", nlohmann::json{{"direction", direction}, {"world", s.world->id}}.dump());
    }

    void CenterPlayer(UiState& s, const MapState& model, view::Viewport vp) {
        if (!model.player->show || s.nukeCandidate) return;
        view::CenterOn(s.view, model.player->px, model.player->py, vp, s.world->mapW, s.world->mapH);
        Native("fullScreenMapCenterPlayer");
    }

    void ToggleOptions(UiState& s) {
        s.trailPanel = s.trailPlaying = s.trailReplay = false;
        s.options = !s.options;
        s.focusOptions = s.options;
        s.activityPanel = s.pinList = false;
        if (s.options) {
            s.activityCompact = true;
            s.focusPanel = s.focusCard = false;
            s.resultsOpen = false;
            s.menu.reset();
            s.travel.reset();
            s.dragging = false;
            s.hover.reset();
            s.click.reset();
        }
        CloseActivityCard(s);
    }

    void DrawChrome(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        fusionui::kit::SetTextScale(kTextBase * static_cast<float>(model.preferences->textScale) * style::FontScale(theme::Look()));
        DrawNotice(s, frame);
        // The gallery draws its own hints and the respawn choice its own panel.
        if (!s.world || s.galleryOpen || RespawnActive(model)) return;
        const bool pipboy = client.IsPipboy();
        const ImVec2 statusAnchor = DrawHeader(client, s, model, frame, pipboy);
        if (s.resultsOpen) s.options = false;
        // Static text over the map belongs to the canvas layer, under every panel.
        ImGui::Begin("##canvas");
        // The Pip-Boy shows the date, carry weight and caps around its own map.
        if (!pipboy) DrawDate(ImGui::GetWindowDrawList(), model, statusAnchor);
        const float reputationScale = frame.height / 1080.0F * s.interfaceScale;
        // The location list covers that corner, and its panel is see-through.
        const float resourcesTop = pipboy || s.locationList ? frame.height - BottomBarHeight() :
            DrawResources(ImGui::GetWindowDrawList(), client, model, frame, ReputationHeight(model, reputationScale));
        if (!s.locationList)
            DrawReputation(ImGui::GetWindowDrawList(), client, {frame.width - 40 * Px(frame), resourcesTop - 16 * Px(frame)}, reputationScale);
        ImGui::End();
        DrawFooter(s, model, frame, pipboy);
    }
}
