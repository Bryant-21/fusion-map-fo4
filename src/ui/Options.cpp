#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/GameStyle.h"
#include "fusionui/Keybindings.h"
#include "fusionui/Kit.h"
#include "fusionui/modern/Theme.h"
#include "fusionui/modern/Widgets.h"
#include "fusionui/screens/ColorPicker.h"
#include <span>
#include "ui/Theme.h"
#include "map/MapPreferences.h"
#include "map/RealisticMap.h"
#include "map/view/MarkerColors.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Panels.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <format>

namespace fo76mm::ui {
    namespace {
        // Set by Fusion Settings' Reset all (render thread, after the page drew); the next hosted frame applies it.
        std::atomic<bool> settingsResetRequested{};

        namespace theme = fo76mm::ui::theme;
        namespace modern = fusionui::modern;
        struct MapMode {
            const char* id;
            const char* label;
            const char* description;
        };
        constexpr std::array<MapMode, 7> kMapModes{{
            {"vanilla", "Standard", "This worldspace's original map. Fallout 4's own maps are hand-drawn, so places sit only roughly where they are, as on the Pip-Boy. Realistic is exact."},
            {"realistic", "Realistic", "Textured overhead scenery. Builds and caches the entire outdoor map in the background; original map shown until ready."},
            {"live", "Live", "The world itself from above, with the current weather, while you stand outdoors in it and the map pauses the game. Elsewhere the world's map, or its Relief Atlas topography where it has none."},
            {"color", "Color", "A prepared color map, with automatic coloring when unavailable."},
            {"dynamic", "Dynamic Color", "Color the current worldspace's map as it is drawn."},
            {"pip", "Pip-Boy", "Show the map in your Pip-Boy screen colors."},
            {"custom", "Custom", "An installed custom image, or the original map when unavailable."},
        }};
        struct CursorSpeed {
            double value;
            const char* label;
        };
        constexpr std::array<CursorSpeed, 4> kCursorSpeeds{{{1.0, "Slow"}, {1.5, "Normal"}, {2.25, "Fast"}, {3.0, "Very fast"}}};

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }
        ImU32 Col(view::Rgb c, int alpha = 255) { return IM_COL32(c.r, c.g, c.b, alpha); }

        struct OptionsWidgets {
            bool hosted;

            float TextSize(float size) const { return hosted ? modern::theme::Px(size) : Text(size); }
            ImFont* Regular() const { return hosted ? modern::theme::CurrentFonts().body : theme::Fonts().regular; }
            ImFont* Bold() const { return hosted ? modern::theme::CurrentFonts().bold : theme::Fonts().bold; }
            ImU32 Ink() const { return hosted ? modern::theme::Text : theme::Ink(); }
            ImU32 Edge() const { return hosted ? modern::theme::Border : theme::Edge(); }
            ImU32 Accent() const { return hosted ? modern::theme::Accent : fusionui::kit::Accent(); }
            ImU32 Popup() const { return hosted ? modern::theme::Surface : theme::Fill(IM_COL32(24, 28, 29, 255)); }

            void Heading(const char* text) const {
                if (hosted) modern::w::Title(text);
                else panel::Heading(text);
            }
            void SubHeading(const char* text) const {
                if (hosted) modern::w::Heading(text);
                else panel::SubHeading(text);
            }
            void Note(const char* text) const {
                if (hosted) modern::w::Wrapped(text, modern::theme::Muted);
                else panel::Note(text);
            }
            bool Button(const char* label, bool on, float px, bool enabled = true, float height = 0, float width = 0) const {
                if (!hosted) return panel::Button(label, on, px, enabled, height, width);
                return on ? modern::w::Primary(label, enabled, {width, height}) : modern::w::Button(label, enabled, {width, height});
            }
            bool Toggle(const char* label, bool on, float px) const {
                return hosted ? modern::w::Switch(label, on) : panel::Toggle(label, on, px);
            }
        };

        bool LocalStyleSelector(const char* id, std::string& style) {
            std::vector<std::pair<std::string, std::string>> styles{
                {i18n::Text("Automatic"), "auto"}, {i18n::Text("Map image"), "standard"}, {i18n::Text("Realistic"), "realistic"}, {i18n::Text("Live"), "live"}};
            for (const auto& relief : topo::Styles) styles.emplace_back(i18n::Text(relief.label), relief.id);
            std::string label = styles.front().first;
            for (const auto& [name, value] : styles)
                if (value == style) label = name;
            bool changed = false;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo(id, label.c_str())) {
                for (const auto& [name, value] : styles)
                    if (ImGui::Selectable(name.c_str(), value == style) && value != style) {
                        style = value;
                        changed = true;
                    }
                ImGui::EndCombo();
            }
            return changed;
        }

        bool MapStyleSelector(std::string& mode, float px, const std::string& terrainStatus, const OptionsWidgets& widgets) {
            const auto selected = std::ranges::find(kMapModes, mode, &MapMode::id);
            const int terrainStyle = topo::StyleIndex(mode);
            const std::string label = i18n::Text(terrainStyle >= 0 ? topo::Styles[terrainStyle].label :
                (selected == kMapModes.end() ? "Standard" : selected->label));
            const float width = std::min(430 * px, ImGui::GetIO().DisplaySize.x - 32 * px);
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::SetNextWindowSizeConstraints({width, 0}, {width, ImGui::GetIO().DisplaySize.y - 32 * px});
            ImGui::PushStyleColor(ImGuiCol_PopupBg, widgets.Popup());
            bool changed = false;
            if (ImGui::BeginCombo("##mapStyle", label.c_str(), ImGuiComboFlags_HeightLargest)) {
                const auto accent = ImGui::ColorConvertU32ToFloat4(widgets.Accent());
                ImGui::PushStyleColor(ImGuiCol_Header, {accent.x, accent.y, accent.z, 0.18F});
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, {accent.x, accent.y, accent.z, 0.28F});
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, {accent.x, accent.y, accent.z, 0.38F});
                const auto row = [&](const auto& choice, bool enabled) {
                    const bool active = mode == choice.id;
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    const float rowWidth = ImGui::GetContentRegionAvail().x;
                    const float wrap = rowWidth - 40 * px;
                    const auto title = i18n::Text(choice.label);
                    const auto details = i18n::Text(choice.description);
                    ImGui::PushFont(widgets.Regular(), widgets.TextSize(14));
                    const float descriptionHeight = ImGui::CalcTextSize(details.c_str(), nullptr, false, wrap).y;
                    ImGui::PopFont();
                    ImGui::PushID(choice.id);
                    if (ImGui::Selectable("##style", active, enabled ? 0 : ImGuiSelectableFlags_Disabled,
                                          {0, widgets.TextSize(18) + descriptionHeight + 18 * px})) {
                        changed = mode != choice.id;
                        mode = choice.id;
                    }
                    if (active) ImGui::SetItemDefaultFocus();
                    auto* list = ImGui::GetWindowDrawList();
                    list->AddText(widgets.Bold(), widgets.TextSize(18), {at.x + 8 * px, at.y + 4 * px},
                                  enabled ? widgets.Ink() : modern::theme::Faint, title.c_str());
                    list->AddText(widgets.Regular(), widgets.TextSize(14), {at.x + 8 * px, at.y + widgets.TextSize(18) + 8 * px},
                                  widgets.hosted ? modern::theme::Muted : IM_COL32(184, 198, 187, 255), details.c_str(), nullptr, wrap);
                    const ImVec2 dot{at.x + rowWidth - 12 * px, at.y + widgets.TextSize(18) / 2 + 4 * px};
                    list->AddCircle(dot, 5 * px, active ? widgets.Accent() : widgets.Edge(), 12, px);
                    if (active) list->AddCircleFilled(dot, 3 * px, widgets.Accent());
                    ImGui::PopID();
                };
                for (const auto& choice : kMapModes) row(choice, true);
                ImGui::SeparatorText(i18n::Text("TOPOGRAPHY").c_str());
                if (!terrainStatus.empty()) ImGui::TextWrapped("%s", terrainStatus.c_str());
                for (const auto& choice : topo::Styles) row(choice, true);
                ImGui::PopStyleColor(3);
                ImGui::EndCombo();
            }
            ImGui::PopStyleColor();
            return changed;
        }

        // "#RRGGBB", or "" when the value is not a colour.
        std::string MarkerColorHex(std::string_view value) {
            const auto c = view::ParseColor(value);
            return c ? std::format("#{:02X}{:02X}{:02X}", std::clamp(c->r, 0, 255), std::clamp(c->g, 0, 255), std::clamp(c->b, 0, 255))
                     : std::string();
        }

        // A "#RRGGBB" color's swatch, which opens the picker.
        bool ColorRow(const char* id, std::string& color, const MapState& model, float px) {
            const auto hud = view::ResolveColor("hud", model.hudColor, model.accent) & ~IM_COL32_A_MASK;
            const auto pipboy = view::ResolveColor("pipboy", model.hudColor, model.accent) & ~IM_COL32_A_MASK;
            const std::array<std::uint32_t, 2> swatches{hud, pipboy};
            auto rgb = view::ResolveColor(color, model.hudColor, model.accent) & ~IM_COL32_A_MASK;
            if (!fusionui::screens::ColorSwatch(id, rgb, swatches, px * 1.2F)) return false;
            color = std::format("#{:02X}{:02X}{:02X}", rgb & 0xFF, rgb >> 8 & 0xFF, rgb >> 16 & 0xFF);
            return true;
        }

        bool ColorSourceSelector(const char* id, std::string& color, const MapState& model) {
            const bool custom = view::ParseColor(color).has_value();
            const auto current = custom ? i18n::Text("Custom") : color == "hud" ? i18n::Text("HUD (game settings)") : i18n::Text("Pip-Boy (game settings)");
            bool changed = false;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo(id, current.c_str())) {
                for (const auto& [label, source] : {std::pair{"HUD (game settings)", "hud"},
                                                   {"Pip-Boy (game settings)", "pipboy"}, {"Custom", "custom"}}) {
                    const bool selected = source == std::string_view("custom") ? custom : color == source ||
                        (color.empty() && source == std::string_view("pipboy"));
                    if (ImGui::Selectable(i18n::Text(label).c_str(), selected) && !selected) {
                        if (source == std::string_view("custom")) {
                            const auto rgb = view::ResolveColor(color, model.hudColor, model.accent);
                            color = std::format("#{:02X}{:02X}{:02X}", rgb & 0xFF, rgb >> 8 & 0xFF, rgb >> 16 & 0xFF);
                        } else color = source;
                        changed = true;
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            return changed;
        }

        void PersistSetting(const char* name, const nlohmann::json& value) {
            Native("fullScreenMapSetSetting", nlohmann::json{{"name", name}, {"value", value}}.dump());
        }

        void SaveConfig(const ConfigState& config) { MapModel::Get().SetConfig(config); }

        bool TopographyControls(ConfigState& config, const topo::Terrain* terrain, const std::string& terrainStatus) {
            if (topo::StyleIndex(config.mapMode) < 0) return false;
            if (!terrain) {
                ImGui::TextWrapped("%s", terrainStatus.c_str());
                return false;
            }
            bool changed = false;
            ImGui::SeparatorText(i18n::Text("TERRAIN").c_str());
            ImGui::TextUnformatted(i18n::Text("Contour spacing (game units)").c_str());
            const std::string spacing = config.topoInterval < 8 ? i18n::Format("Auto ({:.0f})", terrain->interval) :
                std::format("{:.0f}", config.topoInterval);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##topoInterval", spacing.c_str())) {
                for (const int interval : {0, 32, 64, 128, 256, 512, 1024}) {
                    const auto label = interval ? std::to_string(interval) : i18n::Text("Auto");
                    if (ImGui::Selectable(label.c_str(), config.topoInterval == interval)) {
                        config.topoInterval = interval;
                        PersistSetting("topoInterval", config.topoInterval);
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::TextUnformatted(i18n::Text("Relief strength").c_str());
            float relief = static_cast<float>(config.topoRelief);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::SliderFloat("##topoRelief", &relief, 0, 6, "%.1f", ImGuiSliderFlags_AlwaysClamp)) {
                config.topoRelief = relief;
                changed = true;
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) PersistSetting("topoRelief", config.topoRelief);
            ImGui::TextUnformatted(i18n::Text("Light direction").c_str());
            int light = static_cast<int>(config.topoLight);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::SliderInt("##topoLight", &light, 0, 360, "%d deg", ImGuiSliderFlags_AlwaysClamp)) {
                config.topoLight = light;
                changed = true;
            }
            if (ImGui::IsItemDeactivatedAfterEdit()) PersistSetting("topoLight", config.topoLight);
            const auto toggle = [&](const char* label, const char* key, bool& value) {
                if (ImGui::Checkbox(label, &value)) {
                    PersistSetting(key, value);
                    changed = true;
                }
            };
            toggle(i18n::Text("Contours").c_str(), "topoContours", config.topoContours);
            toggle(i18n::Text("Coastline").c_str(), "topoCoast", config.topoCoast);
            toggle(i18n::Text("Underwater contours").c_str(), "topoUnderwater", config.topoUnderwater);
            ImGui::TextWrapped("%s", i18n::Text("Hatched areas have no terrain data. Buildings and bridges are not represented.").c_str());
            ImGui::Spacing();
            return changed;
        }

    }

    void SavePreferences(UiState& s, const PreferencesState& p) {
        MapModel::Get().SetPreferences(p);
        // The colorblind palette is FusionUI.toml [Style] sColorblind; the map's model follows it (MapClient ShareColorblind).
        if (fusionui::colorblind::Saved() != p.colorblindPalette) fusionui::colorblind::Save(p.colorblindPalette);
        s.travel.reset();
        s.hover.reset();
        Native("fullScreenMapPreferences", nlohmann::json{{"friendly", p.friendly},
                                                          {"neutral", p.neutral},
                                                          {"enemies", p.enemies},
                                                          {"companions", p.companions},
                                                          {"corpses", p.corpses},
                                                          {"vendors", p.vendors},
                                                          {"legendaryOnly", p.legendaryOnly},
                                                          {"detectedOnly", p.detectedOnly},
                                                          {"actorRadius", p.actorRadius},
                                                          {"textSize", p.textScale},
                                                          {"interfaceScale", p.interfaceScale},
                                                          {"alternateColors", p.alternateColors},
                                                          {"colorblindPalette", p.colorblindPalette},
                                                          {"uiColor", p.uiColor},
                                                          {"workshopMode", p.workshopMode},
                                                          {"questTab", p.questTab}, {"questSort", p.questSort}, {"questArt", p.questArt},
                                                          {"mOpens", p.mOpens},
                                                          {"glanceRange", p.glanceRange},
                                                          {"glanceRealistic", p.glanceRealistic},
                                                          {"glanceHold", p.glanceHold},
                                                          {"realisticSize", p.realisticSize},
                                                          {"pauseGame", p.pauseGame},
                                                          {"twelveHourClock", p.twelveHourClock},
                                                          {"minimap", p.minimap},
                                                          {"minimapRealistic", p.minimapRealistic},
                                                          {"minimapShape", p.minimapShape},
                                                          {"minimapStyle", p.minimapStyle},
                                                          {"glanceStyle", p.glanceStyle},
                                                          {"minimapBorder", p.minimapBorder},
                                                          {"interiorDoors", p.interiorDoors},
                                                          {"outdoorDoors", p.outdoorDoors}, {"outdoorDoorRange", p.outdoorDoorRange},
                                                          {"townNames", p.townNames}, {"characterInfo", p.characterInfo}, {"worldSwitcher", p.worldSwitcher},
                                                          {"untrackedQuests", p.untrackedQuests},
                                                          {"enemyLevels", p.enemyLevels},
                                                          {"minimapX", p.minimapX}, {"minimapY", p.minimapY},
                                                          {"minimapSize", p.minimapSize}, {"minimapRange", p.minimapRange},
                                                          {"minimapInteriorRange", p.minimapInteriorRange},
                                                          {"minimapNorthUp", p.minimapNorthUp}, {"minimapOpacity", p.minimapOpacity},
                                                          {"minimapIconScale", p.minimapIconScale},
                                                          {"minimapEnemyShape", p.minimapEnemyShape},
                                                          {"minimapFriendlyShape", p.minimapFriendlyShape},
                                                          {"minimapCompanionShape", p.minimapCompanionShape},
                                                          {"minimapQuestEdge", p.minimapQuestEdge},
                                                          {"minimapSightOnly", p.minimapSightOnly},
                                                          {"minimapEnemiesInCombat", p.minimapEnemiesInCombat},
                                                          {"teamMap", p.teamMap}, {"teamMinimap", p.teamMinimap}, {"travelingVendors", p.travelingVendors},
                                                          {"iconEnemyColor", p.iconEnemyColor},
                                                          {"iconFriendlyColor", p.iconFriendlyColor},
                                                          {"iconCompanionColor", p.iconCompanionColor},
                                                          {"iconQuestColor", p.iconQuestColor},
                                                          {"iconPlayerColor", p.iconPlayerColor},
                                                          {"fogOfWar", p.fogOfWar},
                                                          {"clusters", p.clusters},
                                                          {"legend", p.legend},
                                                          {"questMarkerPreview", p.questMarkerPreview},
                                                          {"recordTrail", p.recordTrail},
                                                          {"showTrail", p.showTrail},
                                                          {"trailAllSessions", p.trailAllSessions},
                                                          {"showSupplyLines", p.showSupplyLines},
                                                          {"trailInterval", p.trailInterval},
                                                          {"locationCategories", p.locationCategories},
                                                          {"savedLocationCategories", p.savedLocationCategories},
                                                          {"paidTravel", p.paidTravel}, {"travelCostMultiplier", p.travelCostMultiplier},
                                                          {"travelFromAllInteriors", p.travelFromAllInteriors},
                                                          {"survivalFastTravel", p.survivalFastTravel},
                                                          {"instantFastTravel", p.instantFastTravel}, {"arrowQuestNames", p.arrowQuestNames}}
                                               .dump());
    }

    namespace {

        void PersistMarkerStyle(const UiState& s) {
            if (!s.world || s.world->settingsKey.empty()) return;
            Native("fullScreenMapSetSetting", nlohmann::json{{"markerWorld", s.world->settingsKey},
                                                             {"scale", s.markerScale},
                                                             {"color", s.markerColor.empty() ? "pipboy" : s.markerColor},
                                                             {"colorSet", s.markerColorSet},
                                                             {"colorize", s.markerColorize}}
                                                  .dump());
        }

        void ApplyMarkerStyle(UiState& s, double scale, std::string_view color) {
            s.markerScale = std::clamp(scale, 0.25, 4.0);
            s.markerColor = color == "hud" || color == "pipboy" ? std::string(color) : MarkerColorHex(color);
            s.hover.reset();
        }

        void FlowNext(float width, float px) {
            const float gap = 6 * px;
            const float right = ImGui::GetItemRectMax().x + gap + width;
            if (right <= ImGui::GetCurrentWindow()->WorkRect.Max.x) ImGui::SameLine(0, gap);
            else ImGui::Dummy({0, gap - ImGui::GetStyle().ItemSpacing.y});
        }

        float ButtonWidth(const char* label) {
            return ImGui::CalcTextSize(label, nullptr, true).x + ImGui::GetStyle().FramePadding.x * 2;
        }

        // Their names on the realtime map's pages, and their ids in MapHotkey.cpp.
        constexpr std::pair<const char*, const char*> kRealtimeKeys[]{{"Keyboard key", "RealtimeMapKey"}, {"Controller button", "RealtimeMap"}};

        void SettingHelp(const char* text) {
            if (ImGui::IsItemHovered() || fusionui::kit::ItemNavFocused()) ImGui::SetTooltip("%s", text);
        }

        void DrawIconControls(UiState& s, const MapState& model, float px, const OptionsWidgets& widgets) {
            const auto pip = MakePaletteContext(s, model).pip;
            bool persist = false;
            ImGui::PushFont(widgets.Regular(), widgets.TextSize(16));
            const float label = 58 * px, rowHeight = 36 * px;
            // Drawn, not laid out, so every item in the row shares the row's top.
            const auto rowLabel = [&](const char* text) {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                ImGui::GetWindowDrawList()->AddText({at.x, at.y + (rowHeight - ImGui::GetFontSize()) / 2}, widgets.Ink(), text);
                ImGui::Dummy({label, rowHeight});
                ImGui::SameLine();
            };

            rowLabel(i18n::Text("Size").c_str());
            if (widgets.Button("\xE2\x88\x92##iconSizeDown", false, px, true, rowHeight)) {
                ApplyMarkerStyle(s, std::round((s.markerScale - 0.1) * 100) / 100, s.markerColor);
                persist = true;
            }
            ImGui::SameLine();
            const auto size = std::format("{}%", static_cast<int>(std::lround(s.markerScale * 100)));
            const ImVec2 valueAt = ImGui::GetCursorScreenPos();
            ImGui::Dummy({56 * px, rowHeight});
            ImGui::PushFont(widgets.Bold(), widgets.TextSize(16));
            const ImVec2 valueSize = ImGui::CalcTextSize(size.c_str());
            ImGui::GetWindowDrawList()->AddText({valueAt.x + (56 * px - valueSize.x) / 2, valueAt.y + (rowHeight - valueSize.y) / 2},
                                                widgets.Accent(), size.c_str());
            ImGui::PopFont();
            ImGui::SameLine();
            if (widgets.Button("+##iconSizeUp", false, px, true, rowHeight)) {
                ApplyMarkerStyle(s, std::round((s.markerScale + 0.1) * 100) / 100, s.markerColor);
                persist = true;
            }

            const bool colorblind = view::FindColorblindPalette(model.preferences->colorblindPalette) != nullptr;
            if (colorblind) widgets.Note(i18n::Text("Icon colors follow the colorblind palette in Map Options.").c_str());
            ImGui::BeginDisabled(colorblind);
            if (ColorSourceSelector("##iconColorSource", s.markerColor, model)) {
                s.markerColorize = false;
                s.hover.reset();
                persist = true;
            }
            const bool customColor = view::ParseColor(s.markerColor).has_value();
            if (customColor) {
                rowLabel(i18n::Text("Color").c_str());
                ImGui::BeginDisabled(s.markerColorize);
                if (ColorRow("##iconColor", s.markerColor, model, px)) {
                    ApplyMarkerStyle(s, s.markerScale, s.markerColor);
                    s.pickerDirty = true;
                }
                ImGui::EndDisabled();
            }

            rowLabel(i18n::Text("Mode").c_str());
            if (widgets.Button(i18n::Text("Colorize").c_str(), s.markerColorize, px, true, rowHeight)) {
                s.markerColorize = !s.markerColorize;
                ApplyMarkerStyle(s, s.markerScale, s.markerColor);
                persist = true;
            }
            ImGui::SameLine();
            const auto chosenSet = view::FindMarkerColorSet(s.markerColorSet);
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {ImGui::GetStyle().FramePadding.x, (rowHeight - ImGui::GetFontSize()) / 2});
            const bool setsOpen = ImGui::BeginCombo("##colorSet", chosenSet ? chosenSet->name.c_str() : i18n::Text("Automatic colors").c_str());
            ImGui::PopStyleVar();
            if (!setsOpen) SettingHelp(i18n::Text("Colorize's colors. Put your own color files in Data/F4SE/Plugins/FusionMap/colors.").c_str());
            if (setsOpen) {
                const auto choice = [&](const std::string& label, const std::string& id) {
                    const bool selected = chosenSet ? chosenSet->id == id : id.empty();
                    if (ImGui::Selectable((label + "##" + id).c_str(), selected)) {
                        s.markerColorSet = id;
                        s.markerColorize = true;
                        s.hover.reset();
                        persist = true;
                    }
                    if (selected) ImGui::SetItemDefaultFocus();
                };
                choice(i18n::Text("Automatic colors"), {});
                for (const auto& set : view::GetMarkerColorSets()) choice(set->name, set->id);
                ImGui::EndCombo();
            }

            // Saved when the drag ends.
            if (s.pickerDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                s.pickerDirty = false;
                persist = true;
            }

            ImGui::EndDisabled();
            if (widgets.Button((i18n::Text("Default") + "##iconStyleReset").c_str(), false, px, true, rowHeight)) {
                ApplyMarkerStyle(s, s.world->markerDefaultScale, s.world->markerDefaultColor);
                s.markerColorize = false;
                s.markerColorSet.clear();
                if (!s.world->settingsKey.empty())
                    Native("fullScreenMapSetSetting", nlohmann::json{{"markerWorld", s.world->settingsKey}, {"reset", true}}.dump());
            }
            ImGui::PopFont();
            if (persist) PersistMarkerStyle(s);
        }

        void ResetAllSettings(ConfigState& config, PreferencesState& prefs) {
            ResetSettings(config);
            const nlohmann::json saved{{"mapMode", config.mapMode}, {"crt", config.crt}, {"crtCurve", config.crtCurve},
                {"crtFlicker", config.crtFlicker}, {"scanlines", config.scanlines}, {"topoInterval", config.topoInterval},
                {"topoRelief", config.topoRelief}, {"topoLight", config.topoLight}, {"topoContours", config.topoContours},
                {"topoCoast", config.topoCoast}, {"topoUnderwater", config.topoUnderwater},
                {"showReputation", config.showReputation}, {"cursorSpeed", config.cursorSpeed}};
            for (const auto& [key, value] : saved.items()) PersistSetting(key.c_str(), value);
            prefs = PreferencesState{};
        }

        void DrawOptionsPanel(UiState& s, const MapState& model, const topo::Terrain* terrain, const std::string& terrainStatus,
                              const fusionui::FrameContext& f, bool capturingKey) {
            const OptionsWidgets widgets{false};
            const float px = Px(f);
            const float toolbarTop = f.height - BottomBarHeight();
            const float height = std::min(720 * px, std::max(0.0F, toolbarTop - 128 * px));
            auto config = *model.config;
            auto prefs = *model.preferences;
            bool configChanged = false, prefsChanged = false;
            const auto resetAll = [&] {
                ResetAllSettings(config, prefs);
                configChanged = prefsChanged = true;
            };
            const bool directionalFocus = GImGui->ActiveId == 0 && !capturingKey &&
                !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
            const bool moveToCategories = directionalFocus && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadLeft, false) ||
                ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false));
            const bool moveToSettings = directionalFocus && (ImGui::IsKeyPressed(ImGuiKey_GamepadDpadRight, false) ||
                ImGui::IsKeyPressed(ImGuiKey_RightArrow, false));
            bool focusSettings = false;
            if (moveToCategories) {
                ImGui::NavMoveRequestCancel();
                s.focusOptions = true;
            }
            ImGui::SetNextWindowSize({720 * px, height});
            if (s.focusOptions) ImGui::SetNextWindowFocus();
            if (panel::Begin("##mapOptions", {40 * px, toolbarTop - 16 * px}, {0, 1}, 720 * px, height, px)) {
                widgets.Heading(i18n::Text("MAP OPTIONS").c_str());
                ImGui::Dummy({0, 12 * px});
                const float bodyHeight = ImGui::GetContentRegionAvail().y;
                ImGui::PushStyleColor(ImGuiCol_TableBorderLight, widgets.Edge());
                ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {12 * px, 4 * px});
                if (ImGui::BeginTable("##optionCategories", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV |
                                     ImGuiTableFlags_NoPadOuterX)) {
                    ImGui::TableSetupColumn("Categories", ImGuiTableColumnFlags_WidthFixed, 180 * px);
                    ImGui::TableSetupColumn("Settings", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableNextColumn();
                    if (ImGui::BeginChild("##optionsCategories", {0, bodyHeight}, ImGuiChildFlags_NavFlattened,
                                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                        using Page = UiState::OptionsPage;
                        for (const auto& [label, page] : {std::pair{"Appearance", Page::Appearance}, {"Map layers", Page::Layers},
                                                         {"Nearby NPCs", Page::Actors}, {"Gameplay", Page::Gameplay}, {"Minimap", Page::Minimap},
                                                         {"Realtime Pip-Boy map", Page::Realtime}, {"Journey", Page::Journey}}) {
                            if (s.focusOptions && s.optionsPage == page) ImGui::SetKeyboardFocusHere();
                            const bool pressed = widgets.Button(i18n::Text(label).c_str(), s.optionsPage == page, px, true, 44 * px,
                                ImGui::GetContentRegionAvail().x);
                            const bool focused = ImGui::IsItemFocused();
                            if (pressed || (focused && GImGui->NavCursorVisible))
                                s.optionsPage = page;
                            if (focused && (moveToSettings || (pressed && f.device == fusionui::Device::Gamepad))) {
                                ImGui::NavMoveRequestCancel();
                                focusSettings = true;
                            }
                        }
                        {
                            ImGui::Dummy({0, 16 * px});
                            if (widgets.Button(i18n::Text("Reset all").c_str(), false, px, true, 44 * px, ImGui::GetContentRegionAvail().x))
                                ImGui::OpenPopup("##resetAll");
                            SettingHelp(i18n::Text("Every map setting back to its default. Per-world icon styles have their own Default button.").c_str());
                            if (ImGui::BeginPopup("##resetAll")) {
                                ImGui::TextUnformatted(i18n::Text("Put every map setting back to its default?").c_str());
                                if (widgets.Button(i18n::Text("Reset everything").c_str(), false, px)) {
                                    resetAll();
                                    ImGui::CloseCurrentPopup();
                                }
                                ImGui::SameLine();
                                if (widgets.Button(i18n::Text("Cancel").c_str(), false, px)) ImGui::CloseCurrentPopup();
                                ImGui::EndPopup();
                            }
                        }
                        if (fusionui::kit::ActiveDevice() == FUSIONUI_DEVICE_GAMEPAD) {
                            ImGui::Dummy({0, 16 * px});
                            widgets.Note((i18n::Text("D-pad") + "\n" + i18n::Text("Left: categories") + "\n" + i18n::Text("Right: settings") + "\n" +
                                i18n::Text("Up / Down: move") + "\n" + i18n::Text("A: select   B: back")).c_str());
                        }
                    }
                    ImGui::EndChild();
                    ImGui::TableNextColumn();
                    ImGui::PushID(static_cast<int>(s.optionsPage));
                    if (ImGui::BeginChild("##optionsPage", {0, bodyHeight}, ImGuiChildFlags_NavFlattened)) {
                        if (focusSettings) ImGui::SetKeyboardFocusHere();
                        // Shown on Appearance (the page Map Options opens on) and Gameplay, so players find it.
                        const auto mOpensSelector = [&] {
                            widgets.SubHeading(i18n::Text("M opens").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            constexpr std::pair<const char*, const char*> kMOpens[]{
                                {"Full screen", "fullscreen"}, {"Pip-Boy (realtime)", "pipboy"}, {"Pip-Boy (standard)", "standard"}};
                            const auto* mOpensLabel = kMOpens[0].first;
                            for (const auto& [label, mode] : kMOpens)
                                if (prefs.mOpens == mode) mOpensLabel = label;
                            if (ImGui::BeginCombo("##mOpens", i18n::Text(mOpensLabel).c_str())) {
                                for (const auto& [label, mode] : kMOpens)
                                    if (ImGui::Selectable(i18n::Text(label).c_str(), prefs.mOpens == mode)) {
                                        prefs.mOpens = mode;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            SettingHelp((i18n::Text("Pip-Boy (realtime) raises your arm and shows the map on the Pip-Boy while you keep moving; in power armor the gauntlet opens with the map floating above it as a hologram. M again lowers it. Pip-Boy (standard) leaves M to the game, which opens the Pip-Boy on its MAP page.") + "\n\n" +
                                i18n::Text("To use both maps, bind Realtime Pip-Boy map too. All map and minimap keys and controller buttons: Fusion Settings > Keybindings > Fusion Map.")).c_str());
                        };
                        switch (s.optionsPage) {
                        case UiState::OptionsPage::Appearance: {
                            widgets.Heading(i18n::Text("Appearance").c_str());
                            ImGui::Spacing();
                            widgets.SubHeading(i18n::Text("Map Style").c_str());
                            if (MapStyleSelector(config.mapMode, px, terrainStatus, widgets)) {
                                configChanged = true;
                                config.topoUnderwater = config.mapMode == "topo_ocean";
                                PersistSetting("mapMode", config.mapMode);
                                PersistSetting("topoUnderwater", config.topoUnderwater);
                            }
                            if (TopographyControls(config, terrain, terrainStatus)) configChanged = true;
                            if (config.mapMode == "realistic" && s.world && !s.world->image.starts_with("interior:")) {
                                if (widgets.Button(i18n::Text("Rebuild Realistic render").c_str(), false, px)) {
                                    const auto& w = *s.world;
                                    realistic::Rebake({w.worldspace, w.scenePlugin, w.sceneObject, w.worldBounds});
                                }
                                SettingHelp(i18n::Text("Deletes this world's cached render and builds it again in the background.").c_str());
                            }
                            widgets.SubHeading(i18n::Text("Realistic render size").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            if (ImGui::BeginCombo("##realisticSize", std::format("{0} x {0}", prefs.realisticSize).c_str())) {
                                for (const int size : kRealisticSizes)
                                    if (ImGui::Selectable(std::format("{0} x {0}", size).c_str(), prefs.realisticSize == size) && prefs.realisticSize != size) {
                                        prefs.realisticSize = size;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            SettingHelp(i18n::Text("Per world, on disk and in video memory: 4096 uses 64 MB, 8192 256 MB, 16384 340 MB; a smaller one is used where it will not fit. Changing it deletes the cached renders and builds them again.").c_str());
                            widgets.SubHeading(i18n::Text("Interface style").c_str());
                            {
                                namespace gs = fusionui::gamestyle;
                                auto style = gs::Saved();
                                const auto* current = &gs::kStyles.front();
                                for (const auto& option : gs::kStyles)
                                    if (style.style == option.value) current = &option;
                                ImGui::SetNextItemWidth(-FLT_MIN);
                                if (ImGui::BeginCombo("##interfaceStyle", i18n::Text(current->label).c_str())) {
                                    for (const auto& option : gs::kStyles)
                                        if (ImGui::Selectable(i18n::Text(option.label).c_str(), &option == current) && &option != current) {
                                            style.style = option.value;
                                            gs::Save(style);
                                        }
                                    ImGui::EndCombo();
                                }
                            }
                            SettingHelp(i18n::Text("Shared with Fusion HUD and Fusion Settings > Style. Automatic follows the Pip-Boy you wear, else Fallout 76.").c_str());
                            widgets.SubHeading(i18n::Text("Interface scale").c_str());
                            {
                                // Steps, not a slider: a drag would move the panel under the cursor.
                                const int current = static_cast<int>(std::lround(prefs.interfaceScale * 100));
                                ImGui::SetNextItemWidth(-FLT_MIN);
                                if (ImGui::BeginCombo("##interfaceScale", std::format("{}%", current).c_str(), ImGuiComboFlags_HeightLargest)) {
                                    for (int step = 70; step <= 150; step += 10)
                                        if (ImGui::Selectable(std::format("{}%", step).c_str(), step == current) && step != current) {
                                            prefs.interfaceScale = step / 100.0;
                                            prefsChanged = true;
                                        }
                                    ImGui::EndCombo();
                                }
                            }
                            SettingHelp(i18n::Text("The size of the full-screen map's panels, buttons and text. It stops growing where they would no longer fit your screen.").c_str());
                            mOpensSelector();
                            widgets.SubHeading(i18n::Text("UI color").c_str());
                            if (ColorSourceSelector("##uiColorSource", prefs.uiColor, model)) prefsChanged = true;
                            if (view::ParseColor(prefs.uiColor) && ColorRow("##uiCustomColor", prefs.uiColor, model, px)) {
                                MapModel::Get().SetPreferences(prefs);
                                s.uiColorDirty = true;
                            }
                            if (s.uiColorDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                                s.uiColorDirty = false;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Text, borders, controls and highlights. HUD and Pip-Boy follow your game settings.").c_str());
                            widgets.SubHeading(i18n::Text("Location icons").c_str());
                            if (s.world && !s.world->settingsKey.empty()) {
                                DrawIconControls(s, model, px, widgets);
                            } else widgets.Note(i18n::Text("Load a supported worldspace to change its location icons.").c_str());
                            ImGui::Spacing();
                            if (ImGui::CollapsingHeader(i18n::Text("Screen effects").c_str())) {
                                bool first = true;
                                const auto tool = [&](const char* label, bool on, float height = 0) {
                                    if (!first) FlowNext(ButtonWidth(label), px);
                                    first = false;
                                    return widgets.Button(label, on, px, true, height);
                                };
                                if (tool(i18n::Text("CRT").c_str(), config.crt)) {
                                    config.crt = !config.crt;
                                    configChanged = true;
                                    PersistSetting("crt", config.crt);
                                }
                                if (tool(i18n::Text("Scanlines").c_str(), config.scanlines)) {
                                    config.scanlines = !config.scanlines;
                                    configChanged = true;
                                    PersistSetting("scanlines", config.scanlines);
                                }
                                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::Text("Static horizontal scanlines. Works with CRT off or alongside other effects.").c_str());
                                if (tool(i18n::Text("Curve").c_str(), config.crtCurve)) {
                                    config.crtCurve = !config.crtCurve;
                                    configChanged = true;
                                    PersistSetting("crtCurve", config.crtCurve);
                                }
                                if (tool(i18n::Text("Flicker").c_str(), config.crtFlicker)) {
                                    config.crtFlicker = !config.crtFlicker;
                                    configChanged = true;
                                    PersistSetting("crtFlicker", config.crtFlicker);
                                }
                                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::Text("Gentle screen shimmer with a faint rolling refresh band, like an old TV or monitor.").c_str());
                            }
                            if (ImGui::CollapsingHeader(i18n::Text("Readability").c_str())) {
                                if (widgets.Toggle(i18n::Text("Quest details on marker hover").c_str(), prefs.questMarkerPreview, px)) {
                                    prefs.questMarkerPreview = !prefs.questMarkerPreview;
                                    prefsChanged = true;
                                }
                                if (widgets.Toggle(i18n::Text("Quest Vault Boys").c_str(), prefs.questArt, px)) {
                                    prefs.questArt = !prefs.questArt;
                                    prefsChanged = true;
                                }
                                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", i18n::Text("Plays the quest's Vault Boy animation on its expanded card.").c_str());
                                const auto textLabel = i18n::Format("Text: {}%", static_cast<int>(std::lround(prefs.textScale * 100))) + "###textScale";
                                if (widgets.Button(textLabel.c_str(), false, px)) {
                                    prefs.textScale = prefs.textScale >= 1.39 ? 1.0 : std::round((prefs.textScale + 0.2) * 10) / 10;
                                    prefsChanged = true;
                                }
                                const auto* preset = view::FindColorblindPalette(prefs.colorblindPalette);
                                const auto paletteLabel = i18n::Format("Colorblind: {}", preset ? i18n::Text(preset->label) : i18n::Text("Off"));
                                ImGui::SetNextItemWidth(-FLT_MIN);
                                ImGui::PushStyleColor(ImGuiCol_PopupBg, widgets.Popup());
                                if (ImGui::BeginCombo("##colorblindPalette", paletteLabel.c_str(), ImGuiComboFlags_HeightLarge)) {
                                    if (ImGui::Selectable(i18n::Text("Off (game colors)").c_str(), !preset)) {
                                        prefs.colorblindPalette = "off";
                                        prefsChanged = true;
                                    }
                                    for (const auto& choice : view::ColorblindPalettes) {
                                        const bool selected = prefs.colorblindPalette == choice.id;
                                        const ImVec2 at = ImGui::GetCursorScreenPos();
                                        const float right = at.x + ImGui::GetContentRegionAvail().x;
                                        if (ImGui::Selectable(i18n::Text(choice.label).c_str(), selected)) {
                                            prefs.colorblindPalette = choice.id;
                                            prefsChanged = true;
                                        }
                                        if (selected) ImGui::SetItemDefaultFocus();
                                        float x = right - 76 * px;
                                        for (const auto color : {choice.location, choice.quest, choice.friendly, choice.hostile}) {
                                            ImGui::GetWindowDrawList()->AddRectFilled({x, at.y + 3 * px}, {x + 14 * px, at.y + 17 * px}, Col(color));
                                            x += 19 * px;
                                        }
                                    }
                                    widgets.Note(i18n::Text("Swatches: location, quest, friendly NPC, enemy.").c_str());
                                    ImGui::BeginDisabled(view::FindColorblindPalette(prefs.colorblindPalette) != nullptr);
                                    if (widgets.Toggle(i18n::Text("Blue / orange NPC colors").c_str(), prefs.alternateColors, px)) {
                                        prefs.alternateColors = !prefs.alternateColors;
                                        prefsChanged = true;
                                    }
                                    ImGui::EndDisabled();
                                    widgets.Note(i18n::Text("Overrides custom icon and NPC colors. Off restores your colors.").c_str());
                                    ImGui::EndCombo();
                                }
                                ImGui::PopStyleColor();
                            }
                            if (ImGui::CollapsingHeader(i18n::Text("Icon colors").c_str())) {
                                widgets.Note(i18n::Text("On every map: full-screen, minimap and Pip-Boy. Your colors show over the colorblind palette and color scheme; Default goes back to them.").c_str());
                                const auto vis = MakeVisibility(s, model);
                                auto context = MakePaletteContext(s, model);
                                context.iconColors = false;
                                const auto actorColor = [&](bool hostile, bool companion) {
                                    view::Marker actor;
                                    actor.kind = view::MarkerKind::Actor;
                                    actor.hostile = hostile;
                                    actor.companion = companion;
                                    return view::MarkerPalette(actor, vis, context).bright;
                                };
                                const view::Rgb automatic[]{actorColor(true, false), actorColor(false, false), actorColor(false, true),
                                    view::QuestPaletteFor(prefs.colorblindPalette, false).bright, context.pip.bright};
                                const std::pair<std::string, std::string*> colors[]{{i18n::Text("Enemy color"), &prefs.iconEnemyColor},
                                    {i18n::Text("Friendly / neutral color"), &prefs.iconFriendlyColor}, {i18n::Text("Companion color"), &prefs.iconCompanionColor},
                                    {i18n::Text("Quest color"), &prefs.iconQuestColor}, {i18n::Text("Player color"), &prefs.iconPlayerColor}};
                                const std::array<std::uint32_t, 2> swatches{view::ResolveColor("hud", model.hudColor, model.accent) & ~IM_COL32_A_MASK,
                                    view::ResolveColor("pipboy", model.hudColor, model.accent) & ~IM_COL32_A_MASK};
                                for (std::size_t i = 0; i < std::size(colors); ++i) {
                                    auto& [label, value] = colors[i];
                                    ImGui::PushID(static_cast<int>(i));
                                    ImGui::TextUnformatted(label.c_str());
                                    const auto rgb = view::ParseColor(*value).value_or(automatic[i]);
                                    std::uint32_t picked = IM_COL32(rgb.r, rgb.g, rgb.b, 0);
                                    if (fusionui::screens::ColorSwatch("##color", picked, swatches, px * 1.2F)) {
                                        *value = std::format("#{:02X}{:02X}{:02X}", picked & 0xFF, picked >> 8 & 0xFF, picked >> 16 & 0xFF);
                                        MapModel::Get().SetPreferences(prefs);
                                        s.iconColorDirty = true;
                                    }
                                    if (!value->empty()) {
                                        ImGui::SameLine();
                                        if (widgets.Button(i18n::Text("Default").c_str(), false, px)) {
                                            value->clear();
                                            prefsChanged = true;
                                        }
                                    }
                                    ImGui::PopID();
                                }
                                if (s.iconColorDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                                    s.iconColorDirty = false;
                                    prefsChanged = true;
                                }
                                if (widgets.Button(i18n::Text("Reset icon colors").c_str(), false, px)) {
                                    for (const auto& [label, value] : colors) value->clear();
                                    prefsChanged = true;
                                }
                            }
                            break;
                        }
                        case UiState::OptionsPage::Layers: {
                            widgets.Heading(i18n::Text("Map layers").c_str());
                            if (widgets.Toggle(i18n::Text("Fog of war").c_str(), prefs.fogOfWar, px)) {
                                prefs.fogOfWar = !prefs.fogOfWar;
                                prefsChanged = true;
                            }
                            widgets.Note(i18n::Text("Unexplored terrain is covered. Known locations and quest markers stay visible. Exploration is saved with your character, independently of trails.").c_str());
                            if (widgets.Toggle(i18n::Text("Interior door markers").c_str(), prefs.interiorDoors, px)) {
                                prefs.interiorDoors = !prefs.interiorDoors;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Show ordinary doors on interior maps and the minimap. Quest-door objectives follow the Quest objectives layer.").c_str());
                            if (widgets.Toggle(i18n::Text("Outdoor door markers").c_str(), prefs.outdoorDoors, px)) {
                                prefs.outdoorDoors = !prefs.outdoorDoors;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Outdoors, show nearby doors that lead inside on the minimap and the realtime Pip-Boy map. A quest door replaces the ordinary marker.").c_str());
                            ImGui::BeginDisabled(!prefs.outdoorDoors);
                            ImGui::TextUnformatted(i18n::Text("Outdoor door range (game units)").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            float doorRange = static_cast<float>(prefs.outdoorDoorRange);
                            const bool doorRangeChanged = ImGui::SliderFloat("##outdoorDoorRange", &doorRange, 1024, 8192, "%.0f", ImGuiSliderFlags_AlwaysClamp);
                            if (doorRangeChanged) {
                                prefs.outdoorDoorRange = doorRange;
                                prefsChanged = true;
                            }
                            ImGui::EndDisabled();
                            if (widgets.Toggle(i18n::Text("Town names").c_str(), prefs.townNames, px)) {
                                prefs.townNames = !prefs.townNames;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Fully zoomed out, write the names of shown town and city markers under the region names.").c_str());
                            ImGui::TextUnformatted(i18n::Text("Enemy levels").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            constexpr std::pair<const char*, const char*> kEnemyLevels[]{
                                {"Off", "off"}, {"In tooltips", "tooltips"}, {"In tooltips and on the map", "map"}};
                            const auto* enemyLevels = kEnemyLevels[0].first;
                            for (const auto& [label, mode] : kEnemyLevels)
                                if (prefs.enemyLevels == mode) enemyLevels = label;
                            if (ImGui::BeginCombo("##enemyLevels", i18n::Text(enemyLevels).c_str())) {
                                for (const auto& [label, mode] : kEnemyLevels)
                                    if (ImGui::Selectable(i18n::Text(label).c_str(), prefs.enemyLevels == mode)) {
                                        prefs.enemyLevels = mode;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            SettingHelp(i18n::Text("The level to expect of enemies at discovered places and across the map, colored against yours.").c_str());
                            if (widgets.Toggle(i18n::Text("Show reputation").c_str(), config.showReputation, px)) {
                                config.showReputation = !config.showReputation;
                                configChanged = true;
                                PersistSetting("showReputation", config.showReputation);
                            }
                            if (widgets.Toggle(i18n::Text("Character info").c_str(), prefs.characterInfo, px)) {
                                prefs.characterInfo = !prefs.characterInfo;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Show your level, health and equipped weapon with your carry weight and caps on the full-screen map.").c_str());
                            if (widgets.Toggle(i18n::Text("Map switcher").c_str(), prefs.worldSwitcher, px)) {
                                prefs.worldSwitcher = !prefs.worldSwitcher;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("The arrows and the counter beside the map's name that show the maps of other worlds. Off, only the name is left, and LT / RT and the arrow keys stay on this map. Picking a nuke target or a destination still offers them.").c_str());
                            auto& layers = config.layers;
                            bool layersChanged = false;
                            for (const auto& [label, on] : {std::pair<const char*, bool*>{"Locations", &layers.locations},
                                                            {"Quest objectives", &layers.quests},
                                                            {"Nearby NPCs", &layers.actors},
                                                            {"Public events", &layers.events},
                                                            {"Blast zones", &layers.zones}}) {
                                if (widgets.Toggle(i18n::Text(label).c_str(), *on, px)) {
                                    *on = !*on;
                                    layersChanged = true;
                                }
                            }
                            if (layersChanged) {
                                configChanged = true;
                                s.hover.reset();
                                Native("fullScreenMapSetSetting", nlohmann::json{{"layers",
                                                                                  {{"locations", layers.locations},
                                                                                   {"quests", layers.quests},
                                                                                   {"actors", layers.actors},
                                                                                   {"events", layers.events},
                                                                                   {"zones", layers.zones}}}}
                                                                      .dump());
                            }
                            if (widgets.Toggle(i18n::Text("Untracked quest markers").c_str(), prefs.untrackedQuests, px)) {
                                prefs.untrackedQuests = !prefs.untrackedQuests;
                                prefsChanged = true;
                                s.hover.reset();
                            }
                            SettingHelp(i18n::Text("Off: the full-screen map marks only the quests you track.").c_str());
                            if (widgets.Toggle(i18n::Text("Supply Lines").c_str(), prefs.showSupplyLines, px)) {
                                prefs.showSupplyLines = !prefs.showSupplyLines;
                                prefsChanged = true;
                                s.hover.reset();
                                s.menu.reset();
                            }
                            for (const auto& [label, on] : {std::pair<const char*, bool*>{"Group locations when zoomed out", &prefs.clusters},
                                                            {"Icon legend", &prefs.legend}}) {
                                if (widgets.Toggle(i18n::Text(label).c_str(), *on, px)) {
                                    *on = !*on;
                                    prefsChanged = true;
                                }
                            }
                            widgets.SubHeading(i18n::Text("Location categories").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            ImGui::PushStyleColor(ImGuiCol_PopupBg, widgets.Popup());
                            const auto filterCount = std::popcount(prefs.locationCategories);
                            const auto filterLabel = i18n::Format("Locations: {} / {} categories", filterCount, view::LocationCategories.size());
                            if (ImGui::BeginCombo("##locationFilters", filterLabel.c_str(), ImGuiComboFlags_HeightLargest)) {
                                if (widgets.Button(i18n::Text("All").c_str(), false, px)) { prefs.locationCategories = view::AllLocationCategories; prefsChanged = true; }
                                ImGui::SameLine();
                                if (widgets.Button(i18n::Text("None").c_str(), false, px)) { prefs.locationCategories = 0; prefsChanged = true; }
                                for (std::size_t i = 0; i < view::LocationCategories.size(); ++i) {
                                    const auto bit = 1U << i;
                                    if (widgets.Toggle(i18n::Text(view::LocationCategories[i].label).c_str(), (prefs.locationCategories & bit) != 0, px)) {
                                        prefs.locationCategories ^= bit;
                                        prefsChanged = true;
                                    }
                                }
                                if (widgets.Button(i18n::Text("Save preset").c_str(), false, px)) {
                                    prefs.savedLocationCategories = prefs.locationCategories;
                                    prefsChanged = true;
                                    ShowNotice(s, i18n::Text("Location filter preset saved."));
                                }
                                ImGui::SameLine();
                                if (widgets.Button(i18n::Text("Load preset").c_str(), false, px)) {
                                    prefs.locationCategories = prefs.savedLocationCategories;
                                    prefsChanged = true;
                                }
                                widgets.Note(i18n::Text("Filters location icons and search. Quest objectives and pins keep their own layers.").c_str());
                                ImGui::EndCombo();
                            }
                            ImGui::PopStyleColor();
                            break;
                        }
                        case UiState::OptionsPage::Actors: {
                            widgets.Heading(i18n::Text("Nearby NPCs").c_str());
                            for (const auto& [label, on] : {std::pair<const char*, bool*>{"Friendly", &prefs.friendly},
                                                            {"Neutral", &prefs.neutral},
                                                            {"Enemies", &prefs.enemies},
                                                            {"Companions", &prefs.companions},
                                                            {"Corpses", &prefs.corpses},
                                                            {"Vendors", &prefs.vendors},
                                                            {"Legendary only", &prefs.legendaryOnly}}) {
                                if (widgets.Toggle(i18n::Text(label).c_str(), *on, px)) {
                                    *on = !*on;
                                    prefsChanged = true;
                                }
                            }
                            widgets.Note(i18n::Text("Friendly and neutral NPCs, companions and unlooted corpses appear when they are near you. Enemies, and companions farther away, appear when the compass shows them.").c_str());
                            widgets.Heading(i18n::Text("Team").c_str());
                            for (const auto& [label, on] : {std::pair<const char*, bool*>{"Team on the map", &prefs.teamMap},
                                                            {"Team on the minimap", &prefs.teamMinimap}}) {
                                if (widgets.Toggle(i18n::Text(label).c_str(), *on, px)) {
                                    *on = !*on;
                                    prefsChanged = true;
                                }
                            }
                            widgets.Note(i18n::Text("B21 Teams members, waiting and sent-home ones too, each with its team HUD portrait.").c_str());
                            if (widgets.Toggle(i18n::Text("Traveling vendors on the map").c_str(), prefs.travelingVendors, px)) {
                                prefs.travelingVendors = !prefs.travelingVendors;
                                prefsChanged = true;
                            }
                            widgets.Note(i18n::Text("Trashcan Carla, Cricket, Doc Weathers and Lucas Miller at any distance, following their caravan routes.").c_str());
                            break;
                        }
                        case UiState::OptionsPage::Minimap: {
                            widgets.Heading(i18n::Text("Minimap").c_str());
                            if (widgets.Toggle(i18n::Text("Show minimap on HUD").c_str(), prefs.minimap, px)) {
                                prefs.minimap = !prefs.minimap;
                                prefsChanged = true;
                            }
                            if (widgets.Button(i18n::Text("Move minimap").c_str(), false, px)) {
                                s.minimapPosition = {prefs.minimapX, prefs.minimapY};
                                s.movingMinimap = true;
                            }
                            SettingHelp(i18n::Text("Drag a preview to choose its HUD position, then Save or Cancel.").c_str());
                            ImGui::TextUnformatted(i18n::Text("Minimap style").c_str());
                            if (LocalStyleSelector("##minimapStyle", prefs.minimapStyle)) prefsChanged = true;
                            SettingHelp(i18n::Text("Outdoors. Automatic follows the Map Style. Map image: the world's map. Realistic: the cached whole-world render. Live: the game's top-down renderer, up to 2 Hz. The relief styles draw the terrain.").c_str());
                            ImGui::TextUnformatted(i18n::Text("Rendered map style").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            if (ImGui::BeginCombo("##minimapRenderStyle", (prefs.minimapRealistic ? i18n::Text("Realistic (color scenery)") : i18n::Text("Local map")).c_str())) {
                                for (const bool realistic : {false, true})
                                    if (ImGui::Selectable((realistic ? i18n::Text("Realistic (color scenery)") : i18n::Text("Local map")).c_str(), prefs.minimapRealistic == realistic)) {
                                        prefs.minimapRealistic = realistic;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            SettingHelp(i18n::Text("Applies indoors and to the Live style. Rendered scenery is fully revealed, including unexplored areas.").c_str());
                            ImGui::TextUnformatted(i18n::Text("Rotation").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            const auto rotationLabel = [](bool northUp) { return northUp ? i18n::Text("North up") : i18n::Text("With the player"); };
                            if (ImGui::BeginCombo("##minimapRotation", rotationLabel(prefs.minimapNorthUp).c_str())) {
                                for (const bool northUp : {false, true})
                                    if (ImGui::Selectable(rotationLabel(northUp).c_str(), prefs.minimapNorthUp == northUp)) {
                                        prefs.minimapNorthUp = northUp;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            SettingHelp(i18n::Text("With the player, the minimap turns as you do. North up keeps it still and turns your arrow.").c_str());
                            ImGui::TextUnformatted(i18n::Text("Shape").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            const auto shapeLabel = prefs.minimapShape == "rounded" ? i18n::Text("Rounded square") : prefs.minimapShape == "square" ? i18n::Text("Square") : i18n::Text("Circle");
                            if (ImGui::BeginCombo("##minimapShape", shapeLabel.c_str())) {
                                for (const auto& [label, shape] : {std::pair{"Circle", "circle"}, {"Square", "square"}, {"Rounded square", "rounded"}})
                                    if (ImGui::Selectable(i18n::Text(label).c_str(), prefs.minimapShape == shape)) {
                                        prefs.minimapShape = shape;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            ImGui::TextUnformatted(i18n::Text("Border").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            const auto borderLabel = prefs.minimapBorder == "off" ? i18n::Text("Off") : prefs.minimapBorder == "black" ? i18n::Text("Black") : i18n::Text("HUD color");
                            if (ImGui::BeginCombo("##minimapBorder", borderLabel.c_str())) {
                                for (const auto& [label, border] : {std::pair{"HUD color", "hud"}, {"Black", "black"}, {"Off", "off"}})
                                    if (ImGui::Selectable(i18n::Text(label).c_str(), prefs.minimapBorder == border)) {
                                        prefs.minimapBorder = border;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            const auto slider = [&](const char* label, double& value, float min, float max, const char* format) {
                                float current = static_cast<float>(value);
                                ImGui::TextUnformatted(label);
                                ImGui::PushID(label);
                                ImGui::SetNextItemWidth(-FLT_MIN);
                                const bool changed = ImGui::SliderFloat("##value", &current, min, max, format, ImGuiSliderFlags_AlwaysClamp);
                                if (changed) {
                                    value = current;
                                    prefsChanged = true;
                                }
                                ImGui::PopID();
                                return changed;
                            };
                            const auto zoomControls = [&](const std::string& label, double& range) {
                                ImGui::PushID(&range);
                                double zoom = 4096.0 / range;
                                if (slider(label.c_str(), zoom, 0.25F, 4, "%.2fx")) range = 4096.0 / zoom;
                                if (widgets.Button(i18n::Text("Zoom in").c_str(), false, px)) {
                                    range = std::max(1024.0, range / 1.25);
                                    prefsChanged = true;
                                }
                                ImGui::SameLine();
                                if (widgets.Button(i18n::Text("Zoom out").c_str(), false, px)) {
                                    range = std::min(16384.0, range * 1.25);
                                    prefsChanged = true;
                                }
                                ImGui::TextDisabled("%s", i18n::Format("Center to edge: {:.0f} game units", range).c_str());
                                ImGui::PopID();
                            };
                            zoomControls(i18n::Text("Outdoor zoom (larger = closer)"), prefs.minimapRange);
                            zoomControls(i18n::Text("Indoor zoom (larger = closer)"), prefs.minimapInteriorRange);
                            slider(i18n::Text("Horizontal position (0 = left, 1 = right)").c_str(), prefs.minimapX, 0, 1, "%.2f");
                            slider(i18n::Text("Vertical position (0 = top, 1 = bottom)").c_str(), prefs.minimapY, 0, 1, "%.2f");
                            slider(i18n::Text("Size (pixels at 1080p)").c_str(), prefs.minimapSize, 160, 480, "%.0f px");
                            const auto percent = [&](const char* label, double& value, float min, float max, const char* help) {
                                double shown = value * 100;
                                if (slider(label, shown, min, max, "%.0f%%")) value = std::round(shown) / 100;
                                SettingHelp(help);
                            };
                            percent(i18n::Text("Opacity").c_str(), prefs.minimapOpacity, 10, 100,
                                i18n::Text("How solid the whole minimap is. Lower lets the game show through.").c_str());
                            percent(i18n::Text("Icon size").c_str(), prefs.minimapIconScale, 50, 200,
                                i18n::Text("The size of the minimap's markers, objective arrows and player arrow.").c_str());
                            widgets.SubHeading(i18n::Text("Minimap Icons").c_str());
                            using Option = std::pair<std::string, const char*>;
                            const auto choice = [&](const std::string& label, std::string& value, std::span<const Option> options) {
                                ImGui::TextUnformatted(label.c_str());
                                ImGui::SetNextItemWidth(-FLT_MIN);
                                const auto current = std::ranges::find(options, std::string_view(value), [](const auto& o) { return std::string_view(o.second); });
                                if (ImGui::BeginCombo(("##" + label).c_str(), (current == options.end() ? options.front() : *current).first.c_str())) {
                                    for (const auto& [text, id] : options)
                                        if (ImGui::Selectable(text.c_str(), value == id)) {
                                            value = id;
                                            prefsChanged = true;
                                        }
                                    ImGui::EndCombo();
                                }
                            };
                            const Option shapes[]{{i18n::Text("Map icon"), "icon"}, {i18n::Text("Dot"), "dot"},
                                {i18n::Text("Arrow (shows facing)"), "arrow"}, {i18n::Text("Diamond"), "diamond"}, {i18n::Text("Square"), "square"}};
                            choice(i18n::Text("Enemy shape"), prefs.minimapEnemyShape, shapes);
                            choice(i18n::Text("Friendly / neutral shape"), prefs.minimapFriendlyShape, shapes);
                            choice(i18n::Text("Companion shape"), prefs.minimapCompanionShape, shapes);
                            const Option edges[]{{i18n::Text("Inside the border"), "inside"}, {i18n::Text("On the border"), "on"},
                                {i18n::Text("Outside the border"), "outside"}};
                            choice(i18n::Text("Quest arrows"), prefs.minimapQuestEdge, edges);
                            SettingHelp(i18n::Text("Where arrows to objectives beyond the minimap's range sit.").c_str());
                            if (widgets.Toggle(i18n::Text("Only NPCs in sight").c_str(), prefs.minimapSightOnly, px)) {
                                prefs.minimapSightOnly = !prefs.minimapSightOnly;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Hide NPCs you have no line of sight to. Companions always show.").c_str());
                            if (widgets.Toggle(i18n::Text("Enemies only in combat").c_str(), prefs.minimapEnemiesInCombat, px)) {
                                prefs.minimapEnemiesInCombat = !prefs.minimapEnemiesInCombat;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Hide enemies until you are in combat.").c_str());
                            widgets.Note(i18n::Text("A key or controller button that shows or hides the minimap: Fusion Settings > Keybindings > Fusion Map.").c_str());
                            widgets.Note(i18n::Text("The player stays centered. Rendered scenery is fully revealed; outdoors it is limited to loaded cells. Marker layers and compass NPC filters still apply.").c_str());
                            break;
                        }
                        case UiState::OptionsPage::Realtime: {
                            widgets.Heading(i18n::Text("Realtime Pip-Boy map").c_str());
                            widgets.Note(i18n::Text("Give it a key or a controller button of its own, or set M opens to Pip-Boy (realtime).").c_str());
                            const auto keyButton = [&](const char* label) { return widgets.Button(label, false, px); };
                            for (const auto& [label, id] : kRealtimeKeys) {
                                widgets.SubHeading(i18n::Text(label).c_str());
                                s.capturingKey |= fusionui::keys::HotkeyEditor("FusionMap", id, keyButton);
                            }
                            ImGui::Spacing();
                            if (widgets.Toggle(i18n::Text("Hold to show").c_str(), prefs.glanceHold, px)) {
                                prefs.glanceHold = !prefs.glanceHold;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("On: the Pip-Boy map stays up only while its key is held. Off: one press raises it, the next lowers it.").c_str());
                            widgets.SubHeading(i18n::Text("Pip-Boy map zoom").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            float glanceZoom = static_cast<float>(6144.0 / prefs.glanceRange);
                            const bool zoomChanged = ImGui::SliderFloat("##glanceZoom", &glanceZoom, 0.375F, 3, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
                            if (zoomChanged) {
                                prefs.glanceRange = 6144.0 / glanceZoom;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("How much of the area the Pip-Boy map shows: larger = closer.").c_str());
                            widgets.SubHeading(i18n::Text("Pip-Boy map style").c_str());
                            if (LocalStyleSelector("##glanceStyle", prefs.glanceStyle)) prefsChanged = true;
                            SettingHelp(i18n::Text("Outdoors on the realtime Pip-Boy. Automatic follows the Map Style; the choices are the minimap's.").c_str());
                            if (widgets.Toggle(i18n::Text("Realistic interiors").c_str(), prefs.glanceRealistic, px)) {
                                prefs.glanceRealistic = !prefs.glanceRealistic;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Indoors the realtime Pip-Boy map shows the colour render, like the full-screen map's Realistic style. Off: the local-map look.").c_str());
                            break;
                        }
                        case UiState::OptionsPage::Journey: {
                            widgets.Heading(i18n::Text("Journey").c_str());
                            if (widgets.Toggle(i18n::Text("Show journey on map").c_str(), prefs.showTrail, px)) {
                                prefs.showTrail = !prefs.showTrail;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("The faint line along the path you have walked outdoors, on the full-screen map, the Pip-Boy map and the minimap. Hiding it does not stop the recording.").c_str());
                            if (widgets.Toggle(i18n::Text("Record outdoor movement").c_str(), prefs.recordTrail, px)) {
                                prefs.recordTrail = !prefs.recordTrail;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Saves the path you walk outdoors with your character. Turning it off keeps what is already recorded.").c_str());
                            if (widgets.Button(i18n::Text("Play back journey").c_str(), s.trailPanel, px, prefs.showTrail, 0, ImGui::GetContentRegionAvail().x)) {
                                s.trailPanel = true;
                                s.options = false;
                                s.activityPanel = false;
                                CloseActivityCard(s);
                            }
                            SettingHelp(i18n::Text("Replays the path you have walked. Pick a session or dates, the speed, and which history to show.").c_str());
                            break;
                        }
                        case UiState::OptionsPage::Gameplay: {
                            widgets.Heading(i18n::Text("Gameplay").c_str());
                            mOpensSelector();
                            widgets.SubHeading(i18n::Text("Game time").c_str());
                            if (widgets.Toggle(i18n::Text("Pause game while map is open").c_str(), prefs.pauseGame, px)) {
                                prefs.pauseGame = !prefs.pauseGame;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Turn off for moving enemy icons and live nuke timers. The world keeps running while you use the map.").c_str());

                            if (widgets.Toggle(i18n::Text("12-hour clock").c_str(), prefs.twelveHourClock, px)) {
                                prefs.twelveHourClock = !prefs.twelveHourClock;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Show times on the map as 2:30 PM instead of 14:30.").c_str());

                            widgets.SubHeading(i18n::Text("Objective arrows").c_str());
                            if (widgets.Toggle(i18n::Text("Quest names under arrows").c_str(), prefs.arrowQuestNames, px)) {
                                prefs.arrowQuestNames = !prefs.arrowQuestNames;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Objectives off the map's edge show as arrows, on the full-screen map, the minimap and the realtime Pip-Boy. Turn on to write each quest's name under its arrow.").c_str());

                            widgets.SubHeading(i18n::Text("Travel").c_str());
                            if (widgets.Toggle(i18n::Text("Spend caps to fast travel").c_str(), prefs.paidTravel, px)) {
                                prefs.paidTravel = !prefs.paidTravel;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Up to 60 caps within a region; 150 caps to change regions. Travel Agent gives 30% off.").c_str());
                            ImGui::BeginDisabled(!prefs.paidTravel);
                            ImGui::TextUnformatted(i18n::Text("Fast travel cost multiplier").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            float costMultiplier = static_cast<float>(prefs.travelCostMultiplier);
                            if (ImGui::SliderFloat("##travelCostMultiplier", &costMultiplier, 1, 10, "%.2fx", ImGuiSliderFlags_AlwaysClamp)) {
                                prefs.travelCostMultiplier = std::round(costMultiplier * 4) / 4;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Multiplies every fare, in steps of 0.25. Travel Agent's 30% comes off the multiplied fare.").c_str());
                            ImGui::EndDisabled();
                            if (widgets.Toggle(i18n::Text("Fast travel from all interiors").c_str(), prefs.travelFromAllInteriors, px)) {
                                prefs.travelFromAllInteriors = !prefs.travelFromAllInteriors;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Fallout 4 lets you fast travel only from interiors marked for it. Turn on to travel from any interior; combat and the game's other limits still apply.").c_str());
                            if (widgets.Toggle(i18n::Text("Fast travel in Survival").c_str(), prefs.survivalFastTravel, px)) {
                                prefs.survivalFastTravel = !prefs.survivalFastTravel;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Turn on to fast travel in Survival as on other difficulties; combat, weight and the game's other limits still apply. Off, Survival allows only the destinations it lists, which mods such as Safe Travels choose.").c_str());
                            if (widgets.Toggle(i18n::Text("Instant fast travel").c_str(), prefs.instantFastTravel, px)) {
                                prefs.instantFastTravel = !prefs.instantFastTravel;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Turn on so fast travel takes no game time: the clock, Survival needs and timed effects stay as they were when you left.").c_str());
                            widgets.SubHeading(i18n::Text("Workshops").c_str());
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            if (ImGui::BeginCombo("##workshopMode", (prefs.workshopMode == "expanded" ? i18n::Text("Expanded") : i18n::Text("Standard")).c_str())) {
                                for (const auto& [label, mode] : {std::pair{"Standard", "standard"}, {"Expanded", "expanded"}})
                                    if (ImGui::Selectable(i18n::Text(label).c_str(), prefs.workshopMode == mode)) {
                                        prefs.workshopMode = mode;
                                        prefsChanged = true;
                                    }
                                ImGui::EndCombo();
                            }
                            SettingHelp(i18n::Text("Standard shows basic ratings. Expanded adds supply balances, shortages and connections.").c_str());
                            widgets.SubHeading(i18n::Text("Controller").c_str());
                            const auto speed = std::find_if(kCursorSpeeds.begin(), kCursorSpeeds.end(),
                                                            [&](const auto& step) { return step.value >= config.cursorSpeed - 0.01; });
                            const auto& current = speed == kCursorSpeeds.end() ? kCursorSpeeds.back() : *speed;
                            const auto speedLabel = i18n::Format("Cursor speed: {}", i18n::Text(current.label)) + "###cursorSpeed";
                            if (widgets.Button(speedLabel.c_str(), false, px)) {
                                const auto next = (&current - kCursorSpeeds.data() + 1) % static_cast<std::ptrdiff_t>(kCursorSpeeds.size());
                                config.cursorSpeed = kCursorSpeeds[static_cast<std::size_t>(next)].value;
                                configChanged = true;
                                PersistSetting("cursorSpeed", config.cursorSpeed);
                            }
                            SettingHelp(i18n::Text("Right stick moves the cursor, left stick pans the map.").c_str());
                            if (ImGui::CollapsingHeader(i18n::Text("Advanced").c_str())) {
                                if (widgets.Toggle(i18n::Text("Show debug toggles").c_str(), config.debug, px)) {
                                    config.debug = !config.debug;
                                    if (!config.debug) config.showAll = config.fastTravelAll = false;
                                    s.menu.reset();
                                    s.travel.reset();
                                    configChanged = true;
                                    Native("fullScreenMapSetSetting", nlohmann::json{{"showDebugToggles", config.debug},
                                                                                     {"showAll", config.showAll},
                                                                                     {"fastTravelAll", config.fastTravelAll}}
                                                                          .dump());
                                }
                                if (config.debug) {
                                    if (widgets.Toggle(i18n::Text("Show All").c_str(), config.showAll, px)) {
                                        config.showAll = !config.showAll;
                                        configChanged = true;
                                        PersistSetting("showAll", config.showAll);
                                    }
                                    if (widgets.Toggle(i18n::Text("Fast Travel All").c_str(), config.fastTravelAll, px)) {
                                        config.fastTravelAll = !config.fastTravelAll;
                                        configChanged = true;
                                        PersistSetting("fastTravelAll", config.fastTravelAll);
                                    }
                                }
                            }
                            break;
                        }
                        }
                    }
                    ImGui::EndChild();
                    ImGui::PopID();
                    ImGui::EndTable();
                }
                ImGui::PopStyleVar();
                ImGui::PopStyleColor();
            }
            panel::End();
            s.revealOptionsFocus = s.focusOptions || focusSettings;
            s.focusOptions = false;
            if (configChanged) SaveConfig(config);
            if (prefsChanged) SavePreferences(s, prefs);
        }

        void DrawLegend(const UiState& s, const MapState& model, const fusionui::FrameContext& f) {
            const float px = Px(f);
            const auto& fonts = theme::Fonts();
            std::string worldspace = s.world->worldspace.empty() ? s.world->id : s.world->worldspace;
            std::transform(worldspace.begin(), worldspace.end(), worldspace.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool events = worldspace == "appalachia";
            if (panel::Begin("##mapLegend", {40 * px, 112 * px}, {0, 0}, 260 * px, f.height, px,
                             ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing)) {
                ImGui::PushFont(fonts.regular, Text(20));
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent()), "%s", i18n::Text("Map Legend").c_str());
                ImGui::PopFont();
                const float icon = 25 * px;
                auto* list = ImGui::GetWindowDrawList();
                const auto row = [&](const char* text, auto&& drawIcon) {
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    const float height = std::max(icon, ImGui::GetTextLineHeight());
                    drawIcon(ImVec2{at.x + icon / 2, at.y + height / 2});
                    ImGui::SetCursorScreenPos({at.x + icon + 12 * px, at.y + (height - ImGui::GetTextLineHeight()) / 2});
                    ImGui::TextUnformatted(text);
                    ImGui::SetCursorScreenPos({at.x, at.y + height + 9 * px});
                    ImGui::Dummy({0, 0});
                };
                const auto vis = MakeVisibility(s, model);
                const auto paletteCtx = MakePaletteContext(s, model);
                std::vector<std::pair<const char*, const char*>> items{
                    {"fo4_Quest", "Quest target"}, {"fo4_QuestDoor", "Quest entrance"}, {"fo4_Settlement", "Workshop"}, {"b21_Pin_note", "Saved pin"}};
                if (events) items.push_back({"fo76_PublicEvent", "Public event"});
                for (const auto& [sym, text] : items) {
                    view::Marker marker;
                    marker.sym = sym;
                    marker.kind = marker.sym == "fo4_Settlement" ? view::MarkerKind::Location : view::MarkerKind::Quest;
                    marker.st = 2;
                    const auto palette = view::FindColorblindPalette(paletteCtx.colorblindPalette) ?
                        view::MarkerPalette(marker, vis, paletteCtx) : view::QuestPalette;
                    const fusionui::Palette4 tint{Col(palette.shadow), Col(palette.dim), Col(palette.mid), Col(palette.bright)};
                    row(i18n::Text(text).c_str(), [&](ImVec2 c) {
                        if (!DrawBuiltinIcon(list, sym, c, icon, 1.0F, paletteCtx.colorblindPalette)) fusionui::icons::Draw(list, sym, c, icon, tint);
                    });
                }
                for (const bool hostile : {false, true}) {
                    view::Marker actor;
                    actor.kind = view::MarkerKind::Actor;
                    actor.hostile = hostile;
                    const auto color = Col(view::MarkerPalette(actor, vis, paletteCtx).bright);
                    row((hostile ? i18n::Text("Enemy") : i18n::Text("Friendly / neutral")).c_str(), [&](ImVec2 c) {
                        list->AddRectFilled({c.x - 5 * px, c.y - 5 * px}, {c.x + 5 * px, c.y + 5 * px}, color);
                    });
                }
                view::Marker corpse;
                corpse.kind = view::MarkerKind::Actor;
                corpse.dead = true;
                row(i18n::Text("Unlooted corpse").c_str(), [&](ImVec2 c) {
                    const float r = 5 * px;
                    list->AddQuad({c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y},
                        Col(view::MarkerPalette(corpse, vis, paletteCtx).bright), 2 * px);
                });
                if (events) ImGui::TextUnformatted(("\xE2\x97\x8F " + i18n::Text("Blast zone")).c_str());
            }
            panel::End();
        }
    }

    void RequestSettingsReset() { settingsResetRequested = true; }

    namespace {
        namespace w = fusionui::modern::w;
        using SettingsPage = UiState::SettingsPage;
        constexpr int kSettingsPageCount = 8;
        using Option = std::pair<std::string, const char*>;

        std::string PageTitle(SettingsPage page) {
            switch (page) {
            case SettingsPage::General: return i18n::Text("General");
            case SettingsPage::FullMap: return i18n::Text("Full-Screen Map");
            case SettingsPage::PipboyMap: return i18n::Text("Realtime Pip-Boy map");
            case SettingsPage::Minimap: return i18n::Text("Minimap");
            case SettingsPage::Markers: return i18n::Text("Markers & Icons");
            case SettingsPage::Npcs: return i18n::Text("Nearby NPCs");
            case SettingsPage::Journey: return i18n::Text("Journey");
            case SettingsPage::Travel: return i18n::Text("Travel & Workshops");
            }
            return {};
        }

        std::string PageSummary(SettingsPage page) {
            switch (page) {
            case SettingsPage::General: return i18n::Text("What M opens, the map's interface and the controller.");
            case SettingsPage::FullMap: return i18n::Text("How the full-screen map is drawn and what it shows.");
            case SettingsPage::PipboyMap: return i18n::Text("The map on your wrist while you keep moving: its keys, zoom and style.");
            case SettingsPage::Minimap: return i18n::Text("The minimap on the HUD: its look, place, zoom and icons.");
            case SettingsPage::Markers: return i18n::Text("Which markers the maps show, and their icons and colors.");
            case SettingsPage::Npcs: return i18n::Text("Which nearby people and creatures the maps show.");
            case SettingsPage::Journey: return i18n::Text("The path you have walked: show or hide it, and how it is recorded.");
            case SettingsPage::Travel: return i18n::Text("Fast travel rules and workshop details.");
            }
            return {};
        }

        const char* PageGlyph(SettingsPage page) {
            namespace icon = fusionui::modern::icon;
            switch (page) {
            case SettingsPage::General: return icon::Gear;
            case SettingsPage::FullMap: return icon::Map;
            case SettingsPage::PipboyMap: return "\xEF\x84\x8B";  // tablet
            case SettingsPage::Minimap: return "\xEF\x85\x8E";    // compass
            case SettingsPage::Markers: return icon::Reference;
            case SettingsPage::Npcs: return icon::People;
            case SettingsPage::Journey: return "\xEF\x93\x97";    // route
            case SettingsPage::Travel: return icon::Travel;
            }
            return nullptr;
        }

        std::string Hex(const std::array<float, 3>& rgb) {
            const auto channel = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0F, 1.0F) * 255)); };
            return std::format("#{:02X}{:02X}{:02X}", channel(rgb[0]), channel(rgb[1]), channel(rgb[2]));
        }

        std::array<float, 3> Floats(view::Rgb c) { return {c.r / 255.0F, c.g / 255.0F, c.b / 255.0F}; }

        std::array<float, 3> Floats(std::uint32_t abgr) {
            return {(abgr & 0xFF) / 255.0F, (abgr >> 8 & 0xFF) / 255.0F, (abgr >> 16 & 0xFF) / 255.0F};
        }

        // Rows as Fusion HUD draws them: name left, control right, a dot when not the default, help in the description strip.
        int IndexRow(const std::string& label, int selected, bool changed, std::span<const char* const> labels, std::string_view help = {}) {
            ImGui::PushID(label.c_str());
            w::BeginRow(label, changed);
            const int picked = w::Segmented("##choice", labels, selected);
            w::EndRow(help);
            ImGui::PopID();
            return picked == selected ? -1 : picked;
        }

        bool ChoiceRow(const std::string& label, std::string& value, std::string_view fallback, std::span<const Option> options, std::string_view help = {}) {
            std::vector<const char*> labels;
            int selected = 0;
            for (std::size_t i = 0; i < options.size(); ++i) {
                labels.push_back(options[i].first.c_str());
                if (value == options[i].second) selected = static_cast<int>(i);
            }
            const int picked = IndexRow(label, selected, value != fallback, labels, help);
            if (picked < 0) return false;
            value = options[static_cast<std::size_t>(picked)].second;
            return true;
        }

        bool ToggleRow(const std::string& label, bool& value, bool fallback, std::string_view help = {}) {
            ImGui::PushID(label.c_str());
            w::BeginRow(label, value != fallback);
            const bool pressed = w::Switch("##on", value);
            w::EndRow(help);
            ImGui::PopID();
            if (pressed) value = !value;
            return pressed;
        }

        // `scale` turns the stored value into the shown one (100 for a percentage).
        bool SliderRow(const std::string& label, double& value, double fallback, float min, float max, const char* format,
                       std::string_view help = {}, double scale = 1) {
            auto shown = static_cast<float>(value * scale);
            ImGui::PushID(label.c_str());
            w::BeginRow(label, std::abs(value - fallback) > 1e-6 * std::max(1.0, std::abs(fallback)));
            const bool moved = w::SliderFloat("##value", shown, min, max, format);
            w::EndRow(help);
            ImGui::PopID();
            if (moved) value = shown / scale;
            return moved;
        }

        // A picker drag changes the colour every frame: the caller saves once the mouse is up.
        bool ColorRow(const std::string& label, std::array<float, 3>& rgb, const std::array<float, 3>& fallback, bool changed,
                      std::string_view help = {}) {
            ImGui::PushID(label.c_str());
            w::BeginRow(label, changed);
            const bool edited = w::ColorChooser("##color", rgb, fallback);
            w::EndRow(help);
            ImGui::PopID();
            return edited;
        }

        bool ButtonRow(const std::string& label, const std::string& button, std::string_view help = {}, bool enabled = true) {
            ImGui::PushID(label.c_str());
            w::BeginRow(label);
            const bool pressed = w::Button(button.c_str(), enabled);
            w::EndRow(help);
            ImGui::PopID();
            return pressed;
        }

        void ShowSettingsPage(UiState& s, SettingsPage page) {
            s.settingsPage = page;
            s.settingsScrollTop = true;
        }

        // Saved when the slider is let go, not on every frame of the drag.
        bool topoReliefDirty = false, topoLightDirty = false;

        struct SettingsPageContext {
            UiState& s;
            const MapState& model;
            const topo::Terrain* terrain;
            const std::string& terrainStatus;
            ConfigState& config;
            PreferencesState& prefs;
            bool& configChanged;
            bool& prefsChanged;
        };

        void GeneralPage(SettingsPageContext& c) {
            auto& prefs = c.prefs;
            const PreferencesState defaults;
            w::Heading(i18n::Text("Opening the map"));
            const Option mOpens[]{{i18n::Text("Full screen"), "fullscreen"}, {i18n::Text("Pip-Boy (realtime)"), "pipboy"},
                {i18n::Text("Pip-Boy (standard)"), "standard"}};
            c.prefsChanged |= ChoiceRow(i18n::Text("M opens"), prefs.mOpens, defaults.mOpens, mOpens,
                i18n::Text("Pip-Boy (realtime) raises your arm and shows the map on the Pip-Boy while you keep moving; in power armor the gauntlet opens with the map floating above it as a hologram. M again lowers it. Pip-Boy (standard) leaves M to the game, which opens the Pip-Boy on its MAP page."));
            c.prefsChanged |= ToggleRow(i18n::Text("Pause game while map is open"), prefs.pauseGame, defaults.pauseGame,
                i18n::Text("Turn off for moving enemy icons and live nuke timers. The world keeps running while you use the map."));
            w::Muted(i18n::Text("To use both maps, bind Realtime Pip-Boy map too. All map and minimap keys and controller buttons: Fusion Settings > Keybindings > Fusion Map."));

            w::Heading(i18n::Text("Interface"));
            {
                namespace gs = fusionui::gamestyle;
                auto style = gs::Saved();
                std::vector<std::string> names;
                std::vector<const char*> labels;
                int selected = 0;
                for (std::size_t i = 0; i < gs::kStyles.size(); ++i) {
                    names.push_back(i18n::Text(gs::kStyles[i].label));
                    if (style.style == gs::kStyles[i].value) selected = static_cast<int>(i);
                }
                for (const auto& name : names) labels.push_back(name.c_str());
                if (const int picked = IndexRow(i18n::Text("Interface style"), selected, selected != 0, labels,
                        i18n::Text("Shared with Fusion HUD and Fusion Settings > Style. Automatic follows the Pip-Boy you wear, else Fallout 76."));
                    picked >= 0) {
                    style.style = gs::kStyles[static_cast<std::size_t>(picked)].value;
                    gs::Save(style);
                }
            }
            {
                // Steps, not a slider: a drag would move the panel under the cursor.
                std::vector<std::string> names;
                std::vector<const char*> labels;
                const int current = static_cast<int>(std::lround(prefs.interfaceScale * 100));
                int selected = 3;
                for (int step = 70; step <= 150; step += 10) {
                    if (step == current) selected = static_cast<int>(names.size());
                    names.push_back(std::format("{}%", step));
                }
                for (const auto& name : names) labels.push_back(name.c_str());
                if (const int picked = IndexRow(i18n::Text("Interface scale"), selected, current != 100, labels,
                        i18n::Text("The size of the full-screen map's panels, buttons and text. It stops growing where they would no longer fit your screen."));
                    picked >= 0) {
                    prefs.interfaceScale = (70 + picked * 10) / 100.0;
                    c.prefsChanged = true;
                }
            }
            {
                constexpr double kTextSizes[]{1.0, 1.2, 1.4};
                const char* labels[]{"100%", "120%", "140%"};
                int selected = 0;
                for (int i = 0; i < 3; ++i)
                    if (std::abs(prefs.textScale - kTextSizes[i]) < 0.05) selected = i;
                if (const int picked = IndexRow(i18n::Text("Text size"), selected, selected != 0, labels,
                        i18n::Text("The size of the full-screen map's text.")); picked >= 0) {
                    prefs.textScale = kTextSizes[picked];
                    c.prefsChanged = true;
                }
            }
            {
                const bool custom = view::ParseColor(prefs.uiColor).has_value();
                const std::string names[]{i18n::Text("HUD (game settings)"), i18n::Text("Pip-Boy (game settings)"), i18n::Text("Custom")};
                const char* labels[]{names[0].c_str(), names[1].c_str(), names[2].c_str()};
                const int selected = custom ? 2 : prefs.uiColor == "pipboy" ? 1 : 0;
                const auto help = i18n::Text("Text, borders, controls and highlights. HUD and Pip-Boy follow your game settings.");
                if (const int picked = IndexRow(i18n::Text("UI color"), selected, prefs.uiColor != defaults.uiColor, labels, help); picked >= 0) {
                    const auto rgb = view::ResolveColor(prefs.uiColor, c.model.hudColor, c.model.accent);
                    prefs.uiColor = picked == 0 ? "hud" : picked == 1 ? "pipboy" : std::format("#{:02X}{:02X}{:02X}", rgb & 0xFF, rgb >> 8 & 0xFF, rgb >> 16 & 0xFF);
                    c.prefsChanged = true;
                }
                if (view::ParseColor(prefs.uiColor)) {
                    auto rgb = Floats(*view::ParseColor(prefs.uiColor));
                    if (ColorRow(i18n::Text("Custom UI color"), rgb, Floats(view::ResolveColor("hud", c.model.hudColor, c.model.accent)), true, help)) {
                        prefs.uiColor = Hex(rgb);
                        MapModel::Get().SetPreferences(prefs);
                        c.s.uiColorDirty = true;
                    }
                }
                if (c.s.uiColorDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    c.s.uiColorDirty = false;
                    c.prefsChanged = true;
                }
            }
            c.prefsChanged |= ToggleRow(i18n::Text("12-hour clock"), prefs.twelveHourClock, defaults.twelveHourClock,
                i18n::Text("Show times on the map as 2:30 PM instead of 14:30."));

            w::Heading(i18n::Text("Controller"));
            {
                auto& config = c.config;
                const auto speed = std::find_if(kCursorSpeeds.begin(), kCursorSpeeds.end(),
                                                [&](const auto& step) { return step.value >= config.cursorSpeed - 0.01; });
                const int selected = static_cast<int>((speed == kCursorSpeeds.end() ? kCursorSpeeds.end() - 1 : speed) - kCursorSpeeds.begin());
                std::string names[kCursorSpeeds.size()];
                const char* labels[kCursorSpeeds.size()];
                for (std::size_t i = 0; i < kCursorSpeeds.size(); ++i) {
                    names[i] = i18n::Text(kCursorSpeeds[i].label);
                    labels[i] = names[i].c_str();
                }
                if (const int picked = IndexRow(i18n::Text("Cursor speed"), selected, std::abs(config.cursorSpeed - ConfigState{}.cursorSpeed) > 0.01, labels,
                        i18n::Text("Right stick moves the cursor, left stick pans the map.")); picked >= 0) {
                    config.cursorSpeed = kCursorSpeeds[static_cast<std::size_t>(picked)].value;
                    c.configChanged = true;
                    PersistSetting("cursorSpeed", config.cursorSpeed);
                }
            }

            w::Heading(i18n::Text("Advanced"));
            auto& config = c.config;
            bool debug = config.debug;
            if (ToggleRow(i18n::Text("Show debug toggles"), debug, debug)) {
                config.debug = debug;
                if (!config.debug) config.showAll = config.fastTravelAll = false;
                c.s.menu.reset();
                c.s.travel.reset();
                c.configChanged = true;
                Native("fullScreenMapSetSetting", nlohmann::json{{"showDebugToggles", config.debug}, {"showAll", config.showAll},
                                                                 {"fastTravelAll", config.fastTravelAll}}.dump());
            }
            if (config.debug) {
                if (ToggleRow(i18n::Text("Show All"), config.showAll, false)) {
                    c.configChanged = true;
                    PersistSetting("showAll", config.showAll);
                }
                if (ToggleRow(i18n::Text("Fast Travel All"), config.fastTravelAll, false)) {
                    c.configChanged = true;
                    PersistSetting("fastTravelAll", config.fastTravelAll);
                }
            }
        }

        void TopographyRows(SettingsPageContext& c) {
            auto& config = c.config;
            const ConfigState defaults;
            if (!c.terrain) {
                w::Muted(c.terrainStatus);
                return;
            }
            constexpr int kIntervals[]{0, 32, 64, 128, 256, 512, 1024};
            std::vector<std::string> names;
            std::vector<const char*> labels;
            int selected = 0;
            for (std::size_t i = 0; i < std::size(kIntervals); ++i) {
                names.push_back(kIntervals[i] ? std::to_string(kIntervals[i]) : i18n::Format("Auto ({:.0f})", c.terrain->interval));
                if (static_cast<int>(config.topoInterval) == kIntervals[i]) selected = static_cast<int>(i);
            }
            for (const auto& name : names) labels.push_back(name.c_str());
            if (const int picked = IndexRow(i18n::Text("Contour spacing (game units)"), selected, config.topoInterval != defaults.topoInterval, labels); picked >= 0) {
                config.topoInterval = kIntervals[picked];
                c.configChanged = true;
                PersistSetting("topoInterval", config.topoInterval);
            }
            if (SliderRow(i18n::Text("Relief strength"), config.topoRelief, defaults.topoRelief, 0, 6, "%.1f")) {
                c.configChanged = true;
                topoReliefDirty = true;
            }
            if (SliderRow(i18n::Text("Light direction"), config.topoLight, defaults.topoLight, 0, 360, "%.0f deg")) {
                config.topoLight = std::round(config.topoLight);
                c.configChanged = true;
                topoLightDirty = true;
            }
            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                if (std::exchange(topoReliefDirty, false)) PersistSetting("topoRelief", config.topoRelief);
                if (std::exchange(topoLightDirty, false)) PersistSetting("topoLight", config.topoLight);
            }
            for (const auto& [label, key, value, fallback] : {std::tuple{i18n::Text("Contours"), "topoContours", &config.topoContours, defaults.topoContours},
                                                             {i18n::Text("Coastline"), "topoCoast", &config.topoCoast, defaults.topoCoast},
                                                             {i18n::Text("Underwater contours"), "topoUnderwater", &config.topoUnderwater, defaults.topoUnderwater}})
                if (ToggleRow(label, *value, fallback)) {
                    c.configChanged = true;
                    PersistSetting(key, *value);
                }
            w::Muted(i18n::Text("Hatched areas have no terrain data. Buildings and bridges are not represented."));
        }

        void FullMapPage(SettingsPageContext& c) {
            auto& config = c.config;
            auto& prefs = c.prefs;
            const ConfigState configDefaults;
            const PreferencesState defaults;
            const float px = fusionui::modern::theme::Scale();
            w::Heading(i18n::Text("Map style"));
            ImGui::PushID("mapStyle");
            w::BeginRow(i18n::Text("Map Style"), config.mapMode != configDefaults.mapMode);
            const bool styleChanged = MapStyleSelector(config.mapMode, px, c.terrainStatus, OptionsWidgets{true});
            w::EndRow(i18n::Text("How the full-screen map is drawn. Realistic and the topography styles are built in the background the first time."));
            ImGui::PopID();
            if (styleChanged) {
                c.configChanged = true;
                config.topoUnderwater = config.mapMode == "topo_ocean";
                PersistSetting("mapMode", config.mapMode);
                PersistSetting("topoUnderwater", config.topoUnderwater);
            }
            if (topo::StyleIndex(config.mapMode) >= 0) TopographyRows(c);
            {
                std::string names[std::size(kRealisticSizes)];
                const char* labels[std::size(kRealisticSizes)];
                int selected = 0;
                for (std::size_t i = 0; i < std::size(kRealisticSizes); ++i) {
                    names[i] = std::format("{0} x {0}", kRealisticSizes[i]);
                    labels[i] = names[i].c_str();
                    if (prefs.realisticSize == kRealisticSizes[i]) selected = static_cast<int>(i);
                }
                if (const int picked = IndexRow(i18n::Text("Realistic render size"), selected, prefs.realisticSize != defaults.realisticSize, labels,
                        i18n::Text("Per world, on disk and in video memory: 4096 uses 64 MB, 8192 256 MB, 16384 340 MB; a smaller one is used where it will not fit. Changing it deletes the cached renders and builds them again."));
                    picked >= 0) {
                    prefs.realisticSize = kRealisticSizes[picked];
                    c.prefsChanged = true;
                }
            }
            if (config.mapMode == "realistic" && c.s.world && !c.s.world->image.starts_with("interior:") &&
                ButtonRow(i18n::Text("Realistic render"), i18n::Text("Rebuild Realistic render"),
                          i18n::Text("Deletes this world's cached render and builds it again in the background."))) {
                const auto& world = *c.s.world;
                realistic::Rebake({world.worldspace, world.scenePlugin, world.sceneObject, world.worldBounds});
            }

            w::Heading(i18n::Text("Screen effects"));
            for (const auto& [label, key, value, help] : {std::tuple{i18n::Text("CRT"), "crt", &config.crt, std::string{}},
                     {i18n::Text("Scanlines"), "scanlines", &config.scanlines, i18n::Text("Static horizontal scanlines. Works with CRT off or alongside other effects.")},
                     {i18n::Text("Curve"), "crtCurve", &config.crtCurve, std::string{}},
                     {i18n::Text("Flicker"), "crtFlicker", &config.crtFlicker, i18n::Text("Gentle screen shimmer with a faint rolling refresh band, like an old TV or monitor.")}})
                if (ToggleRow(label, *value, false, help)) {
                    c.configChanged = true;
                    PersistSetting(key, *value);
                }

            w::Heading(i18n::Text("On the map"));
            c.prefsChanged |= ToggleRow(i18n::Text("Fog of war"), prefs.fogOfWar, defaults.fogOfWar,
                i18n::Text("Unexplored terrain is covered. Known locations and quest markers stay visible. Exploration is saved with your character, independently of trails."));
            c.prefsChanged |= ToggleRow(i18n::Text("Town names"), prefs.townNames, defaults.townNames,
                i18n::Text("Fully zoomed out, write the names of shown town and city markers under the region names."));
            c.prefsChanged |= ToggleRow(i18n::Text("Group locations when zoomed out"), prefs.clusters, defaults.clusters);
            c.prefsChanged |= ToggleRow(i18n::Text("Icon legend"), prefs.legend, defaults.legend);
            c.prefsChanged |= ToggleRow(i18n::Text("Character info"), prefs.characterInfo, defaults.characterInfo,
                i18n::Text("Show your level, health and equipped weapon with your carry weight and caps on the full-screen map."));
            c.prefsChanged |= ToggleRow(i18n::Text("Map switcher"), prefs.worldSwitcher, defaults.worldSwitcher, i18n::Text("The arrows and the counter beside the map's name that show the maps of other worlds. Off, only the name is left, and LT / RT and the arrow keys stay on this map. Picking a nuke target or a destination still offers them."));
            if (ToggleRow(i18n::Text("Show reputation"), config.showReputation, configDefaults.showReputation)) {
                c.configChanged = true;
                PersistSetting("showReputation", config.showReputation);
            }
            c.prefsChanged |= ToggleRow(i18n::Text("Quest details on marker hover"), prefs.questMarkerPreview, defaults.questMarkerPreview);
            c.prefsChanged |= ToggleRow(i18n::Text("Quest Vault Boys"), prefs.questArt, defaults.questArt,
                i18n::Text("Plays the quest's Vault Boy animation on its expanded card."));
        }

        void PipboyMapPage(SettingsPageContext& c) {
            auto& prefs = c.prefs;
            const PreferencesState defaults;
            w::Callout(i18n::Text("Give it a key or a controller button of its own, or set M opens to Pip-Boy (realtime)."), w::Tone::Neutral);
            for (const auto& [label, id] : kRealtimeKeys) {
                const auto name = i18n::Text(label);
                w::BeginRow(name);
                c.s.capturingKey |= fusionui::keys::HotkeyEditor("FusionMap", id);
                w::EndRow(i18n::Text("Raises or lowers the realtime Pip-Boy map, whatever M opens is set to."));
            }
            c.prefsChanged |= ToggleRow(i18n::Text("Hold to show"), prefs.glanceHold, defaults.glanceHold,
                i18n::Text("On: the Pip-Boy map stays up only while its key is held. Off: one press raises it, the next lowers it."));
            double zoom = 6144.0 / prefs.glanceRange;
            if (SliderRow(i18n::Text("Pip-Boy map zoom"), zoom, 6144.0 / defaults.glanceRange, 0.375F, 3, "%.2fx",
                          i18n::Text("How much of the area the Pip-Boy map shows: larger = closer."))) {
                prefs.glanceRange = 6144.0 / zoom;
                c.prefsChanged = true;
            }
            std::vector<Option> styles{{i18n::Text("Automatic"), "auto"}, {i18n::Text("Map image"), "standard"}, {i18n::Text("Realistic"), "realistic"},
                {i18n::Text("Live"), "live"}};
            for (const auto& relief : topo::Styles) styles.emplace_back(i18n::Text(relief.label), relief.id);
            c.prefsChanged |= ChoiceRow(i18n::Text("Pip-Boy map style"), prefs.glanceStyle, defaults.glanceStyle, styles,
                i18n::Text("Outdoors on the realtime Pip-Boy. Automatic follows the Map Style; the choices are the minimap's."));
            c.prefsChanged |= ToggleRow(i18n::Text("Realistic interiors"), prefs.glanceRealistic, defaults.glanceRealistic,
                i18n::Text("Indoors the realtime Pip-Boy map shows the colour render, like the full-screen map's Realistic style. Off: the local-map look."));
        }

        void MinimapPage(SettingsPageContext& c) {
            auto& prefs = c.prefs;
            const PreferencesState defaults;
            w::Heading(i18n::Text("Minimap"));
            c.prefsChanged |= ToggleRow(i18n::Text("Show minimap on HUD"), prefs.minimap, defaults.minimap,
                i18n::Text("A key or controller button that shows or hides the minimap: Fusion Settings > Keybindings > Fusion Map."));
            if (ButtonRow(i18n::Text("Minimap position"), i18n::Text("Move minimap"), i18n::Text("Drag a preview to choose its HUD position, then Save or Cancel."))) {
                c.s.minimapPosition = {prefs.minimapX, prefs.minimapY};
                c.s.movingMinimap = true;
            }
            std::vector<Option> styles{{i18n::Text("Automatic"), "auto"}, {i18n::Text("Map image"), "standard"}, {i18n::Text("Realistic"), "realistic"},
                {i18n::Text("Live"), "live"}};
            for (const auto& relief : topo::Styles) styles.emplace_back(i18n::Text(relief.label), relief.id);
            c.prefsChanged |= ChoiceRow(i18n::Text("Minimap style"), prefs.minimapStyle, defaults.minimapStyle, styles,
                i18n::Text("Outdoors. Automatic follows the Map Style. Map image: the world's map. Realistic: the cached whole-world render. Live: the game's top-down renderer, up to 2 Hz. The relief styles draw the terrain."));
            {
                const std::string names[]{i18n::Text("Local map"), i18n::Text("Realistic (color scenery)")};
                const char* labels[]{names[0].c_str(), names[1].c_str()};
                if (const int picked = IndexRow(i18n::Text("Rendered map style"), prefs.minimapRealistic ? 1 : 0, prefs.minimapRealistic != defaults.minimapRealistic,
                        labels, i18n::Text("Applies indoors and to the Live style. Rendered scenery is fully revealed, including unexplored areas.")); picked >= 0) {
                    prefs.minimapRealistic = picked == 1;
                    c.prefsChanged = true;
                }
            }
            {
                const std::string names[]{i18n::Text("With the player"), i18n::Text("North up")};
                const char* labels[]{names[0].c_str(), names[1].c_str()};
                if (const int picked = IndexRow(i18n::Text("Rotation"), prefs.minimapNorthUp ? 1 : 0, prefs.minimapNorthUp != defaults.minimapNorthUp, labels,
                        i18n::Text("With the player, the minimap turns as you do. North up keeps it still and turns your arrow.")); picked >= 0) {
                    prefs.minimapNorthUp = picked == 1;
                    c.prefsChanged = true;
                }
            }
            const Option shapes[]{{i18n::Text("Circle"), "circle"}, {i18n::Text("Square"), "square"}, {i18n::Text("Rounded square"), "rounded"}};
            c.prefsChanged |= ChoiceRow(i18n::Text("Shape"), prefs.minimapShape, defaults.minimapShape, shapes);
            const Option borders[]{{i18n::Text("HUD color"), "hud"}, {i18n::Text("Black"), "black"}, {i18n::Text("Off"), "off"}};
            c.prefsChanged |= ChoiceRow(i18n::Text("Border"), prefs.minimapBorder, defaults.minimapBorder, borders);

            w::Heading(i18n::Text("Size and zoom"));
            const auto zoomRow = [&](const std::string& label, double& range, double fallback) {
                double zoom = 4096.0 / range;
                if (SliderRow(label, zoom, 4096.0 / fallback, 0.25F, 4, "%.2fx",
                              i18n::Format("Larger is closer. Now {:.0f} game units from the center to the edge.", range))) {
                    range = 4096.0 / zoom;
                    c.prefsChanged = true;
                }
            };
            zoomRow(i18n::Text("Outdoor zoom (larger = closer)"), prefs.minimapRange, defaults.minimapRange);
            zoomRow(i18n::Text("Indoor zoom (larger = closer)"), prefs.minimapInteriorRange, defaults.minimapInteriorRange);
            c.prefsChanged |= SliderRow(i18n::Text("Horizontal position (0 = left, 1 = right)"), prefs.minimapX, defaults.minimapX, 0, 1, "%.2f");
            c.prefsChanged |= SliderRow(i18n::Text("Vertical position (0 = top, 1 = bottom)"), prefs.minimapY, defaults.minimapY, 0, 1, "%.2f");
            c.prefsChanged |= SliderRow(i18n::Text("Size (pixels at 1080p)"), prefs.minimapSize, defaults.minimapSize, 160, 480, "%.0f px");
            if (SliderRow(i18n::Text("Opacity"), prefs.minimapOpacity, defaults.minimapOpacity, 10, 100, "%.0f%%",
                          i18n::Text("How solid the whole minimap is. Lower lets the game show through."), 100)) {
                prefs.minimapOpacity = std::round(prefs.minimapOpacity * 100) / 100;
                c.prefsChanged = true;
            }
            if (SliderRow(i18n::Text("Icon size"), prefs.minimapIconScale, defaults.minimapIconScale, 50, 200, "%.0f%%",
                          i18n::Text("The size of the minimap's markers, objective arrows and player arrow."), 100)) {
                prefs.minimapIconScale = std::round(prefs.minimapIconScale * 100) / 100;
                c.prefsChanged = true;
            }

            w::Heading(i18n::Text("Minimap Icons"));
            const Option actorShapes[]{{i18n::Text("Map icon"), "icon"}, {i18n::Text("Dot"), "dot"},
                {i18n::Text("Arrow (shows facing)"), "arrow"}, {i18n::Text("Diamond"), "diamond"}, {i18n::Text("Square"), "square"}};
            c.prefsChanged |= ChoiceRow(i18n::Text("Enemy shape"), prefs.minimapEnemyShape, defaults.minimapEnemyShape, actorShapes);
            c.prefsChanged |= ChoiceRow(i18n::Text("Friendly / neutral shape"), prefs.minimapFriendlyShape, defaults.minimapFriendlyShape, actorShapes);
            c.prefsChanged |= ChoiceRow(i18n::Text("Companion shape"), prefs.minimapCompanionShape, defaults.minimapCompanionShape, actorShapes);
            const Option edges[]{{i18n::Text("Inside the border"), "inside"}, {i18n::Text("On the border"), "on"},
                {i18n::Text("Outside the border"), "outside"}};
            c.prefsChanged |= ChoiceRow(i18n::Text("Quest arrows"), prefs.minimapQuestEdge, defaults.minimapQuestEdge, edges,
                i18n::Text("Where arrows to objectives beyond the minimap's range sit."));
            c.prefsChanged |= ToggleRow(i18n::Text("Only NPCs in sight"), prefs.minimapSightOnly, defaults.minimapSightOnly,
                i18n::Text("Hide NPCs you have no line of sight to. Companions always show."));
            c.prefsChanged |= ToggleRow(i18n::Text("Enemies only in combat"), prefs.minimapEnemiesInCombat, defaults.minimapEnemiesInCombat,
                i18n::Text("Hide enemies until you are in combat."));
            w::Muted(i18n::Text("The player stays centered. Rendered scenery is fully revealed; outdoors it is limited to loaded cells. Marker layers and compass NPC filters still apply."));
        }

        void LocationIconRows(SettingsPageContext& c) {
            auto& s = c.s;
            if (!s.world || s.world->settingsKey.empty()) {
                w::Muted(i18n::Text("Load a supported worldspace to change its location icons."));
                return;
            }
            w::Muted(s.world->title);
            bool persist = false;
            double scale = s.markerScale;
            if (SliderRow(i18n::Text("Location icon size"), scale, s.world->markerDefaultScale, 25, 400, "%.0f%%", {}, 100)) {
                ApplyMarkerStyle(s, std::round(scale * 100) / 100, s.markerColor);
                s.pickerDirty = true;
            }
            const bool colorblind = view::FindColorblindPalette(c.prefs.colorblindPalette) != nullptr;
            ImGui::BeginDisabled(colorblind);
            {
                const bool custom = view::ParseColor(s.markerColor).has_value();
                const std::string names[]{i18n::Text("HUD (game settings)"), i18n::Text("Pip-Boy (game settings)"), i18n::Text("Custom")};
                const char* labels[]{names[0].c_str(), names[1].c_str(), names[2].c_str()};
                const int selected = custom ? 2 : s.markerColor == "hud" ? 0 : 1;
                const auto help = colorblind ? i18n::Text("Icon colors follow the colorblind palette in Map Options.") : std::string{};
                if (const int picked = IndexRow(i18n::Text("Location icon color"), selected, s.markerColor != s.world->markerDefaultColor, labels, help);
                    picked >= 0) {
                    const auto rgb = view::ResolveColor(s.markerColor, c.model.hudColor, c.model.accent);
                    s.markerColor = picked == 0 ? "hud" : picked == 1 ? "pipboy" : std::format("#{:02X}{:02X}{:02X}", rgb & 0xFF, rgb >> 8 & 0xFF, rgb >> 16 & 0xFF);
                    s.markerColorize = false;
                    s.hover.reset();
                    persist = true;
                }
                if (view::ParseColor(s.markerColor)) {
                    auto rgb = Floats(*view::ParseColor(s.markerColor));
                    if (ColorRow(i18n::Text("Custom icon color"), rgb, Floats(view::ResolveColor("hud", c.model.hudColor, c.model.accent)), true)) {
                        ApplyMarkerStyle(s, s.markerScale, Hex(rgb));
                        s.pickerDirty = true;
                    }
                }
            }
            if (ToggleRow(i18n::Text("Colorize"), s.markerColorize, false)) {
                ApplyMarkerStyle(s, s.markerScale, s.markerColor);
                persist = true;
            }
            {
                const auto sets = view::GetMarkerColorSets();
                const auto chosen = view::FindMarkerColorSet(s.markerColorSet);
                std::vector<std::string> names{i18n::Text("Automatic colors")};
                std::vector<std::string> ids{{}};
                int selected = 0;
                for (const auto& set : sets) {
                    if (chosen && chosen->id == set->id) selected = static_cast<int>(names.size());
                    names.push_back(set->name);
                    ids.push_back(set->id);
                }
                std::vector<const char*> labels;
                for (const auto& name : names) labels.push_back(name.c_str());
                if (const int picked = IndexRow(i18n::Text("Colorize colors"), selected, !s.markerColorSet.empty(), labels,
                        i18n::Text("Colorize's colors. Put your own color files in Data/F4SE/Plugins/FusionMap/colors.")); picked >= 0) {
                    s.markerColorSet = ids[static_cast<std::size_t>(picked)];
                    s.markerColorize = true;
                    s.hover.reset();
                    persist = true;
                }
            }
            ImGui::EndDisabled();
            if (s.pickerDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                s.pickerDirty = false;
                persist = true;
            }
            if (ButtonRow(i18n::Text("This world's icons"), i18n::Text("Default"),
                          i18n::Text("Puts this world's location icon size and colors back to its defaults."))) {
                ApplyMarkerStyle(s, s.world->markerDefaultScale, s.world->markerDefaultColor);
                s.markerColorize = false;
                s.markerColorSet.clear();
                Native("fullScreenMapSetSetting", nlohmann::json{{"markerWorld", s.world->settingsKey}, {"reset", true}}.dump());
            } else if (persist) PersistMarkerStyle(s);
        }

        void MarkersPage(SettingsPageContext& c) {
            auto& config = c.config;
            auto& prefs = c.prefs;
            const PreferencesState defaults;
            const view::Layers layerDefaults;
            w::Heading(i18n::Text("Map layers"));
            auto& layers = config.layers;
            bool layersChanged = false;
            for (const auto& [label, on, fallback] : {std::tuple{i18n::Text("Locations"), &layers.locations, layerDefaults.locations},
                                                      {i18n::Text("Quest objectives"), &layers.quests, layerDefaults.quests},
                                                      {i18n::Text("Nearby NPCs"), &layers.actors, layerDefaults.actors},
                                                      {i18n::Text("Public events"), &layers.events, layerDefaults.events},
                                                      {i18n::Text("Blast zones"), &layers.zones, layerDefaults.zones}})
                layersChanged |= ToggleRow(label, *on, fallback);
            if (layersChanged) {
                c.configChanged = true;
                c.s.hover.reset();
                Native("fullScreenMapSetSetting", nlohmann::json{{"layers", {{"locations", layers.locations}, {"quests", layers.quests},
                                                                             {"actors", layers.actors}, {"events", layers.events},
                                                                             {"zones", layers.zones}}}}.dump());
            }
            if (ToggleRow(i18n::Text("Untracked quest markers"), prefs.untrackedQuests, defaults.untrackedQuests,
                          i18n::Text("Off: the full-screen map marks only the quests you track."))) {
                c.prefsChanged = true;
                c.s.hover.reset();
            }
            c.prefsChanged |= ToggleRow(i18n::Text("Quest names under arrows"), prefs.arrowQuestNames, defaults.arrowQuestNames,
                i18n::Text("Objectives off the map's edge show as arrows, on the full-screen map, the minimap and the realtime Pip-Boy. Turn on to write each quest's name under its arrow."));
            if (ToggleRow(i18n::Text("Supply Lines"), prefs.showSupplyLines, defaults.showSupplyLines)) {
                c.prefsChanged = true;
                c.s.hover.reset();
                c.s.menu.reset();
            }
            const Option enemyLevels[]{{i18n::Text("Off"), "off"}, {i18n::Text("In tooltips"), "tooltips"}, {i18n::Text("In tooltips and on the map"), "map"}};
            c.prefsChanged |= ChoiceRow(i18n::Text("Enemy levels"), prefs.enemyLevels, defaults.enemyLevels, enemyLevels,
                i18n::Text("The level to expect of enemies at discovered places and across the map, colored against yours."));

            w::Heading(i18n::Text("Doors"));
            c.prefsChanged |= ToggleRow(i18n::Text("Interior door markers"), prefs.interiorDoors, defaults.interiorDoors,
                i18n::Text("Show ordinary doors on interior maps and the minimap. Quest-door objectives follow the Quest objectives layer."));
            c.prefsChanged |= ToggleRow(i18n::Text("Outdoor door markers"), prefs.outdoorDoors, defaults.outdoorDoors,
                i18n::Text("Outdoors, show nearby doors that lead inside on the minimap and the realtime Pip-Boy map. A quest door replaces the ordinary marker."));
            ImGui::BeginDisabled(!prefs.outdoorDoors);
            c.prefsChanged |= SliderRow(i18n::Text("Outdoor door range (game units)"), prefs.outdoorDoorRange, defaults.outdoorDoorRange, 1024, 8192, "%.0f");
            ImGui::EndDisabled();

            w::Heading(i18n::Text("Location categories"));
            w::Muted(i18n::Text("Filters location icons and search. Quest objectives and pins keep their own layers."));
            for (std::size_t i = 0; i < view::LocationCategories.size(); ++i) {
                const auto bit = 1U << i;
                bool on = (prefs.locationCategories & bit) != 0;
                if (ToggleRow(i18n::Text(view::LocationCategories[i].label), on, true)) {
                    prefs.locationCategories ^= bit;
                    c.prefsChanged = true;
                }
            }
            ImGui::PushID("categoryPreset");
            w::BeginRow(i18n::Text("Category preset"));
            if (w::Button(i18n::Text("All").c_str())) {
                prefs.locationCategories = view::AllLocationCategories;
                c.prefsChanged = true;
            }
            ImGui::SameLine();
            if (w::Button(i18n::Text("None").c_str())) {
                prefs.locationCategories = 0;
                c.prefsChanged = true;
            }
            ImGui::SameLine();
            if (w::Button(i18n::Text("Save preset").c_str())) {
                prefs.savedLocationCategories = prefs.locationCategories;
                c.prefsChanged = true;
            }
            ImGui::SameLine();
            if (w::Button(i18n::Text("Load preset").c_str())) {
                prefs.locationCategories = prefs.savedLocationCategories;
                c.prefsChanged = true;
            }
            w::EndRow();
            ImGui::PopID();

            w::Heading(i18n::Text("Location icons"));
            LocationIconRows(c);

            w::Heading(i18n::Text("Icon colors"));
            {
                const auto* preset = view::FindColorblindPalette(prefs.colorblindPalette);
                std::vector<std::string> names{i18n::Text("Off (game colors)")};
                int selected = 0;
                for (const auto& choice : view::ColorblindPalettes) {
                    if (prefs.colorblindPalette == choice.id) selected = static_cast<int>(names.size());
                    names.push_back(i18n::Text(choice.label));
                }
                std::vector<const char*> labels;
                for (const auto& name : names) labels.push_back(name.c_str());
                ImGui::PushID("colorblind");
                w::BeginRow(i18n::Text("Colorblind"), preset != nullptr);
                const int picked = w::Segmented("##palette", labels, selected);
                if (preset) {
                    // Swatches: location, quest, friendly NPC, enemy.
                    const float side = ImGui::GetTextLineHeight() * 0.8F, gap = side / 3;
                    const ImVec2 at = ImGui::GetCursorScreenPos();
                    float x = at.x;
                    for (const auto color : {preset->location, preset->quest, preset->friendly, preset->hostile}) {
                        ImGui::GetWindowDrawList()->AddRectFilled({x, at.y}, {x + side, at.y + side}, Col(color));
                        x += side + gap;
                    }
                    ImGui::Dummy({x - at.x, side});
                }
                w::EndRow(i18n::Text("Overrides custom icon and NPC colors. Off restores your colors. Swatches: location, quest, friendly NPC, enemy."));
                ImGui::PopID();
                if (picked >= 0 && picked != selected) {
                    prefs.colorblindPalette = picked == 0 ? "off" : view::ColorblindPalettes[static_cast<std::size_t>(picked - 1)].id;
                    c.prefsChanged = true;
                }
            }
            ImGui::BeginDisabled(view::FindColorblindPalette(prefs.colorblindPalette) != nullptr);
            c.prefsChanged |= ToggleRow(i18n::Text("Blue / orange NPC colors"), prefs.alternateColors, defaults.alternateColors);
            ImGui::EndDisabled();
            w::Muted(i18n::Text("On every map: full-screen, minimap and Pip-Boy. Your colors show over the colorblind palette and color scheme; Default goes back to them."));
            const auto vis = MakeVisibility(c.s, c.model);
            auto context = MakePaletteContext(c.s, c.model);
            context.iconColors = false;
            const auto actorColor = [&](bool hostile, bool companion) {
                view::Marker actor;
                actor.kind = view::MarkerKind::Actor;
                actor.hostile = hostile;
                actor.companion = companion;
                return view::MarkerPalette(actor, vis, context).bright;
            };
            const view::Rgb automatic[]{actorColor(true, false), actorColor(false, false), actorColor(false, true),
                view::QuestPaletteFor(prefs.colorblindPalette, false).bright, context.pip.bright};
            const std::pair<std::string, std::string*> colors[]{{i18n::Text("Enemy color"), &prefs.iconEnemyColor},
                {i18n::Text("Friendly / neutral color"), &prefs.iconFriendlyColor}, {i18n::Text("Companion color"), &prefs.iconCompanionColor},
                {i18n::Text("Quest color"), &prefs.iconQuestColor}, {i18n::Text("Player color"), &prefs.iconPlayerColor}};
            for (std::size_t i = 0; i < std::size(colors); ++i) {
                auto& [label, value] = colors[i];
                const auto fallback = Floats(automatic[i]);
                auto rgb = Floats(view::ParseColor(*value).value_or(automatic[i]));
                if (ColorRow(label, rgb, fallback, !value->empty())) {
                    // The chooser's Reset puts back the automatic colour, which is "" so it keeps following the palette.
                    *value = Hex(rgb) == Hex(fallback) ? std::string{} : Hex(rgb);
                    MapModel::Get().SetPreferences(prefs);
                    c.s.iconColorDirty = true;
                }
            }
            if (c.s.iconColorDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                c.s.iconColorDirty = false;
                c.prefsChanged = true;
            }
        }

        void NpcsPage(SettingsPageContext& c) {
            auto& prefs = c.prefs;
            const PreferencesState defaults;
            w::Heading(i18n::Text("Show"));
            for (const auto& [label, on, fallback] : {std::tuple{i18n::Text("Friendly"), &prefs.friendly, defaults.friendly},
                                                      {i18n::Text("Neutral"), &prefs.neutral, defaults.neutral},
                                                      {i18n::Text("Enemies"), &prefs.enemies, defaults.enemies},
                                                      {i18n::Text("Companions"), &prefs.companions, defaults.companions},
                                                      {i18n::Text("Corpses"), &prefs.corpses, defaults.corpses},
                                                      {i18n::Text("Vendors"), &prefs.vendors, defaults.vendors},
                                                      {i18n::Text("Legendary only"), &prefs.legendaryOnly, defaults.legendaryOnly}})
                c.prefsChanged |= ToggleRow(label, *on, fallback);
            w::Muted(i18n::Text("Friendly and neutral NPCs, companions and unlooted corpses appear when they are near you. Enemies, and companions farther away, appear when the compass shows them."));
            w::Heading(i18n::Text("Team"));
            c.prefsChanged |= ToggleRow(i18n::Text("Team on the map"), prefs.teamMap, defaults.teamMap,
                i18n::Text("B21 Teams members, waiting and sent-home ones too, each with its team HUD portrait."));
            c.prefsChanged |= ToggleRow(i18n::Text("Team on the minimap"), prefs.teamMinimap, defaults.teamMinimap,
                i18n::Text("The same members on the HUD minimap."));
            c.prefsChanged |= ToggleRow(i18n::Text("Traveling vendors on the map"), prefs.travelingVendors, defaults.travelingVendors,
                i18n::Text("Trashcan Carla, Cricket, Doc Weathers and Lucas Miller at any distance, following their caravan routes."));
        }

        void JourneyPage(SettingsPageContext& c) {
            auto& prefs = c.prefs;
            const PreferencesState defaults;
            c.prefsChanged |= ToggleRow(i18n::Text("Show journey on map"), prefs.showTrail, defaults.showTrail,
                i18n::Text("The faint line along the path you have walked outdoors, on the full-screen map, the Pip-Boy map and the minimap. Hiding it does not stop the recording."));
            const std::string sessions[]{i18n::Text("Current session"), i18n::Text("All history")};
            const char* labels[]{sessions[0].c_str(), sessions[1].c_str()};
            if (const int picked = IndexRow(i18n::Text("Journey shown"), prefs.trailAllSessions, prefs.trailAllSessions != defaults.trailAllSessions, labels,
                    i18n::Text("A session begins when you load a save or start a new game."));
                picked >= 0) {
                prefs.trailAllSessions = picked == 1;
                c.prefsChanged = true;
            }
            c.prefsChanged |= ToggleRow(i18n::Text("Record outdoor movement"), prefs.recordTrail, defaults.recordTrail,
                i18n::Text("Saves the path you walk outdoors with your character. Turning it off keeps what is already recorded."));
            w::Muted(i18n::Text("To replay it, open the full-screen map: Map Options > Journey > Play back journey."));
        }

        void TravelPage(SettingsPageContext& c) {
            auto& prefs = c.prefs;
            const PreferencesState defaults;
            w::Heading(i18n::Text("Travel"));
            c.prefsChanged |= ToggleRow(i18n::Text("Spend caps to fast travel"), prefs.paidTravel, defaults.paidTravel,
                i18n::Text("Up to 60 caps within a region; 150 caps to change regions. Travel Agent gives 30% off."));
            ImGui::BeginDisabled(!prefs.paidTravel);
            if (SliderRow(i18n::Text("Fast travel cost multiplier"), prefs.travelCostMultiplier, defaults.travelCostMultiplier, 1, 10, "%.2fx",
                          i18n::Text("Multiplies every fare, in steps of 0.25. Travel Agent's 30% comes off the multiplied fare."))) {
                prefs.travelCostMultiplier = std::round(prefs.travelCostMultiplier * 4) / 4;
                c.prefsChanged = true;
            }
            ImGui::EndDisabled();
            c.prefsChanged |= ToggleRow(i18n::Text("Fast travel from all interiors"), prefs.travelFromAllInteriors, defaults.travelFromAllInteriors,
                i18n::Text("Fallout 4 lets you fast travel only from interiors marked for it. Turn on to travel from any interior; combat and the game's other limits still apply."));
            c.prefsChanged |= ToggleRow(i18n::Text("Fast travel in Survival"), prefs.survivalFastTravel, defaults.survivalFastTravel,
                i18n::Text("Turn on to fast travel in Survival as on other difficulties; combat, weight and the game's other limits still apply. Off, Survival allows only the destinations it lists, which mods such as Safe Travels choose."));
            c.prefsChanged |= ToggleRow(i18n::Text("Instant fast travel"), prefs.instantFastTravel, defaults.instantFastTravel,
                i18n::Text("Turn on so fast travel takes no game time: the clock, Survival needs and timed effects stay as they were when you left."));
            w::Heading(i18n::Text("Workshops"));
            const Option modes[]{{i18n::Text("Standard"), "standard"}, {i18n::Text("Expanded"), "expanded"}};
            c.prefsChanged |= ChoiceRow(i18n::Text("Workshops"), prefs.workshopMode, defaults.workshopMode, modes,
                i18n::Text("Standard shows basic ratings. Expanded adds supply balances, shortages and connections."));
        }
    }

    std::vector<fusionui::SettingsEntry> SettingsIndex() {
        // The labels are the rows' names: a search result scrolls to the row of that name and frames it.
        struct Section {
            SettingsPage page;
            std::vector<std::string> labels;
        };
        const Section sections[]{
            {SettingsPage::General, {i18n::Text("M opens"), i18n::Text("Pause game while map is open"), i18n::Text("Interface style"),
                i18n::Text("Interface scale"), i18n::Text("Text size"), i18n::Text("UI color"), i18n::Text("12-hour clock"), i18n::Text("Cursor speed"),
                i18n::Text("Show debug toggles")}},
            {SettingsPage::FullMap, {i18n::Text("Map Style"), i18n::Text("Realistic render size"), i18n::Text("Realistic render"), i18n::Text("CRT"),
                i18n::Text("Scanlines"), i18n::Text("Curve"), i18n::Text("Flicker"), i18n::Text("Fog of war"), i18n::Text("Town names"),
                i18n::Text("Group locations when zoomed out"), i18n::Text("Icon legend"), i18n::Text("Character info"), i18n::Text("Map switcher"),
                i18n::Text("Show reputation"), i18n::Text("Quest details on marker hover"), i18n::Text("Quest Vault Boys")}},
            {SettingsPage::PipboyMap, {i18n::Text("Keyboard key"), i18n::Text("Controller button"), i18n::Text("Hold to show"), i18n::Text("Pip-Boy map zoom"), i18n::Text("Pip-Boy map style"),
                i18n::Text("Realistic interiors")}},
            {SettingsPage::Minimap, {i18n::Text("Show minimap on HUD"), i18n::Text("Minimap position"), i18n::Text("Minimap style"),
                i18n::Text("Rendered map style"), i18n::Text("Rotation"), i18n::Text("Shape"), i18n::Text("Border"), i18n::Text("Outdoor zoom (larger = closer)"),
                i18n::Text("Indoor zoom (larger = closer)"), i18n::Text("Horizontal position (0 = left, 1 = right)"),
                i18n::Text("Vertical position (0 = top, 1 = bottom)"), i18n::Text("Size (pixels at 1080p)"), i18n::Text("Opacity"), i18n::Text("Icon size"),
                i18n::Text("Enemy shape"), i18n::Text("Friendly / neutral shape"), i18n::Text("Companion shape"), i18n::Text("Quest arrows"),
                i18n::Text("Only NPCs in sight"), i18n::Text("Enemies only in combat")}},
            {SettingsPage::Markers, {i18n::Text("Locations"), i18n::Text("Quest objectives"), i18n::Text("Nearby NPCs"), i18n::Text("Public events"),
                i18n::Text("Blast zones"), i18n::Text("Untracked quest markers"), i18n::Text("Quest names under arrows"), i18n::Text("Supply Lines"),
                i18n::Text("Enemy levels"), i18n::Text("Interior door markers"), i18n::Text("Outdoor door markers"),
                i18n::Text("Outdoor door range (game units)"), i18n::Text("Category preset"), i18n::Text("Location icon size"),
                i18n::Text("Location icon color"), i18n::Text("Colorize"), i18n::Text("Colorize colors"), i18n::Text("Colorblind"),
                i18n::Text("Blue / orange NPC colors"), i18n::Text("Enemy color"), i18n::Text("Friendly / neutral color"), i18n::Text("Companion color"),
                i18n::Text("Quest color"), i18n::Text("Player color")}},
            {SettingsPage::Npcs, {i18n::Text("Friendly"), i18n::Text("Neutral"), i18n::Text("Enemies"), i18n::Text("Companions"), i18n::Text("Corpses"),
                i18n::Text("Vendors"), i18n::Text("Legendary only")}},
            {SettingsPage::Journey, {i18n::Text("Show journey on map"), i18n::Text("Journey shown"), i18n::Text("Record outdoor movement")}},
            {SettingsPage::Travel, {i18n::Text("Spend caps to fast travel"), i18n::Text("Fast travel cost multiplier"), i18n::Text("Fast travel from all interiors"),
                i18n::Text("Fast travel in Survival"), i18n::Text("Workshops")}}};
        std::vector<fusionui::SettingsEntry> entries;
        for (const auto& section : sections) {
            const auto title = PageTitle(section.page);
            for (const auto& label : section.labels)
                entries.push_back({label, title, {}, std::format("@{}", static_cast<int>(section.page))});
        }
        for (std::size_t i = 0; i < view::LocationCategories.size(); ++i)
            entries.push_back({i18n::Text(view::LocationCategories[i].label), PageTitle(SettingsPage::Markers), {},
                               std::format("@{}", static_cast<int>(SettingsPage::Markers))});
        return entries;
    }

    void DrawMapSettingsNavigation(MapClient& client) {
        auto& s = client.State();
        for (int i = 0; i < kSettingsPageCount; ++i) {
            const auto page = static_cast<SettingsPage>(i);
            ImGui::PushID(i);
            if (w::NavigationItem("##page", PageTitle(page).c_str(), PageGlyph(page), s.settingsPage == page)) ShowSettingsPage(s, page);
            ImGui::PopID();
        }
    }

    void DrawMapSettings(MapClient& client, const fusionui::FrameContext&) {
        namespace mtheme = fusionui::modern::theme;
        auto& s = client.State();
        const auto& model = client.Model();
        if (const auto jump = fusionui::TakeSettingsJump(client); jump && jump->page.starts_with('@'))
            ShowSettingsPage(s, static_cast<SettingsPage>(std::clamp(std::atoi(jump->page.c_str() + 1), 0, kSettingsPageCount - 1)));
        if (s.world != model.world) {
            s.world = model.world;
            if (s.world) {
                s.markerScale = s.world->markerScale;
                s.markerColor = s.world->markerColor;
                s.markerColorize = s.world->markerColorize;
                s.markerColorSet = s.world->markerColorSet;
            }
        }
        // Shoulder buttons step through the pages, as on Fusion HUD's.
        if (!std::exchange(s.capturingKey, false) && !ImGui::GetIO().WantTextInput && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel)) {
            const int page = static_cast<int>(s.settingsPage);
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadR1, false)) ShowSettingsPage(s, static_cast<SettingsPage>((page + 1) % kSettingsPageCount));
            if (ImGui::IsKeyPressed(ImGuiKey_GamepadL1, false))
                ShowSettingsPage(s, static_cast<SettingsPage>((page + kSettingsPageCount - 1) % kSettingsPageCount));
        }
        auto config = *model.config;
        auto prefs = *model.preferences;
        bool configChanged = false, prefsChanged = false;
        if (settingsResetRequested.exchange(false)) {
            ResetAllSettings(config, prefs);
            configChanged = prefsChanged = true;
        }
        const auto* terrain = topo::StyleIndex(model.config->mapMode) >= 0 ? client.Topography() : nullptr;
        SettingsPageContext context{s, model, terrain, client.TerrainStatus(), config, prefs, configChanged, prefsChanged};
        ImGui::SetCursorPos({mtheme::Px(24), mtheme::Px(20)});
        ImGui::BeginChild("fusionMapSettings", {-mtheme::Px(24), -mtheme::Px(16)});
        if (std::exchange(s.settingsScrollTop, false)) ImGui::SetScrollY(0);
        w::Title(PageTitle(s.settingsPage));
        w::Muted(PageSummary(s.settingsPage));
        ImGui::Dummy({0, mtheme::Px(4)});
        switch (s.settingsPage) {
        case SettingsPage::General: GeneralPage(context); break;
        case SettingsPage::FullMap: FullMapPage(context); break;
        case SettingsPage::PipboyMap: PipboyMapPage(context); break;
        case SettingsPage::Minimap: MinimapPage(context); break;
        case SettingsPage::Markers: MarkersPage(context); break;
        case SettingsPage::Npcs: NpcsPage(context); break;
        case SettingsPage::Journey: JourneyPage(context); break;
        case SettingsPage::Travel: TravelPage(context); break;
        }
        ImGui::EndChild();
        if (configChanged) SaveConfig(config);
        if (prefsChanged) SavePreferences(s, prefs);
    }

    void DrawOptions(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        const bool capturingKey = std::exchange(s.capturingKey, false);
        if (!s.world || model.nuke->active) return;
        if (model.preferences->legend && !s.options) DrawLegend(s, model, frame);
        if (s.options) {
            const auto* terrain = client.Topography();
            DrawOptionsPanel(s, model, terrain, client.TerrainStatus(), frame, capturingKey);
        }
        if (s.trailPanel) DrawTrailControls(client, frame);
    }
}
