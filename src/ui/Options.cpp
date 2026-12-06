#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/GameStyle.h"
#include "fusionui/Kit.h"
#include "fusionui/modern/Widgets.h"
#include "ui/Theme.h"
#include "map/RealisticMap.h"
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
            ImU32 Popup() const { return hosted ? modern::theme::Surface : IM_COL32(24, 28, 29, 255); }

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
                                                          {"enemies", p.enemies},
                                                          {"companions", p.companions},
                                                          {"corpses", p.corpses},
                                                          {"vendors", p.vendors},
                                                          {"legendaryOnly", p.legendaryOnly},
                                                          {"detectedOnly", p.detectedOnly},
                                                          {"actorRadius", p.actorRadius},
                                                          {"textSize", p.textScale},
                                                          {"alternateColors", p.alternateColors},
                                                          {"colorblindPalette", p.colorblindPalette},
                                                          {"uiColor", p.uiColor},
                                                          {"workshopMode", p.workshopMode},
                                                          {"mOpens", p.mOpens},
                                                          {"glanceRange", p.glanceRange},
                                                          {"glanceRealistic", p.glanceRealistic},
                                                          {"pauseGame", p.pauseGame},
                                                          {"minimap", p.minimap},
                                                          {"minimapRealistic", p.minimapRealistic},
                                                          {"minimapShape", p.minimapShape},
                                                          {"minimapStyle", p.minimapStyle},
                                                          {"glanceStyle", p.glanceStyle},
                                                          {"minimapBorder", p.minimapBorder},
                                                          {"interiorDoors", p.interiorDoors},
                                                          {"townNames", p.townNames},
                                                          {"minimapX", p.minimapX}, {"minimapY", p.minimapY},
                                                          {"minimapSize", p.minimapSize}, {"minimapRange", p.minimapRange},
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
                                                          {"paidTravel", p.paidTravel},
                                                          {"travelFromAllInteriors", p.travelFromAllInteriors},
                                                          {"survivalFastTravel", p.survivalFastTravel}, {"arrowQuestNames", p.arrowQuestNames}}
                                               .dump());
    }

    namespace {

        void PersistMarkerStyle(const UiState& s) {
            if (!s.world || s.world->settingsKey.empty()) return;
            Native("fullScreenMapSetSetting", nlohmann::json{{"markerWorld", s.world->settingsKey},
                                                             {"scale", s.markerScale},
                                                             {"color", s.markerColor.empty() ? "pipboy" : s.markerColor},
                                                             {"colorize", s.markerColorize}}
                                                  .dump());
        }

        void ApplyMarkerStyle(UiState& s, double scale, std::string_view color) {
            s.markerScale = std::clamp(scale, 0.25, 4.0);
            s.markerColor = color == "hud" || color == "pipboy" ? std::string(color) : MarkerColorHex(color);
            s.colorInvalid = false;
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
                s.colorInvalid = false;
                s.hover.reset();
                persist = true;
            }
            const bool customColor = view::ParseColor(s.markerColor).has_value();
            if (customColor) {
                rowLabel(i18n::Text("Color").c_str());
                const ImVec2 swatch = ImGui::GetCursorScreenPos();
                const float sw = 20 * px, sy = swatch.y + (rowHeight - sw) / 2;
                auto* list = ImGui::GetWindowDrawList();
                if (s.markerColorize) {
                    constexpr ImU32 stripes[]{IM_COL32(0xFF, 0x5B, 0x35, 255), IM_COL32(0x37, 0x9D, 0xFF, 255),
                                              IM_COL32(0x9C, 0x62, 0xE8, 255), IM_COL32(0x59, 0xC9, 0x6B, 255)};
                    for (int i = 0; i < 4; ++i)
                        list->AddRectFilled({swatch.x + sw * i / 4, sy}, {swatch.x + sw * (i + 1) / 4, sy + sw}, stripes[i]);
                } else {
                    list->AddRectFilled({swatch.x, sy}, {swatch.x + sw, sy + sw},
                        view::ResolveColor(s.markerColor, model.hudColor, model.accent));
                }
                list->AddRect({swatch.x, sy}, {swatch.x + sw, sy + sw}, IM_COL32(255, 255, 255, 184));
                ImGui::Dummy({sw, rowHeight});
                ImGui::SameLine();

                const ImGuiID inputId = ImGui::GetID("##iconColor");
                if (ImGui::GetActiveID() != inputId) {
                    const auto hex = MarkerColorHex(s.markerColor);
                    const auto length = std::min(hex.size(), sizeof(s.colorInput) - 1);
                    hex.copy(s.colorInput, length);
                    s.colorInput[length] = '\0';
                }
                ImGui::BeginDisabled(s.markerColorize || !customColor);
                ImGui::PushStyleColor(ImGuiCol_FrameBg, widgets.hosted ? modern::theme::Input : IM_COL32(2, 10, 6, 230));
                ImGui::PushStyleColor(ImGuiCol_Border, s.colorInvalid ? IM_COL32(0xFF, 0x6B, 0x6B, 255) : widgets.Edge());
                ImGui::PushStyleColor(ImGuiCol_Text, s.colorInvalid ? IM_COL32(0xFF, 0x8B, 0x8B, 255) : widgets.Ink());
                ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7 * px, (rowHeight - ImGui::GetFontSize()) / 2});
                ImGui::SetNextItemWidth(86 * px);
                const bool enter = ImGui::InputTextWithHint("##iconColor", s.markerColor == "hud" ? "HUD" : "PIP-BOY", s.colorInput, sizeof(s.colorInput),
                                                            ImGuiInputTextFlags_CharsUppercase | ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(3);
                ImGui::SameLine();
                const bool apply = widgets.Button(i18n::Text("Apply").c_str(), false, px, true, rowHeight);
                if (enter || apply) {
                    std::string raw(s.colorInput);
                    raw.erase(0, raw.find_first_not_of(" \t"));
                    raw.erase(raw.find_last_not_of(" \t") + 1);
                    const auto color = MarkerColorHex(raw);
                    if (!raw.empty() && color.empty()) {
                        s.colorInvalid = true;
                    } else {
                        ApplyMarkerStyle(s, s.markerScale, color);
                        persist = true;
                    }
                }
                ImGui::EndDisabled();
            }

            rowLabel(i18n::Text("Mode").c_str());
            if (widgets.Button(i18n::Text("Colorize").c_str(), s.markerColorize, px, true, rowHeight)) {
                s.markerColorize = !s.markerColorize;
                ApplyMarkerStyle(s, s.markerScale, s.markerColor);
                persist = true;
            }

            // Saved when the drag ends.
            if (customColor) {
                const auto current = view::ParseColor(s.markerColor).value_or(pip.bright);
                float rgb[3]{current.r / 255.0F, current.g / 255.0F, current.b / 255.0F};
                ImGui::BeginDisabled(s.markerColorize || !customColor);
                ImGui::SetNextItemWidth(160 * px);
                if (ImGui::ColorPicker3("##iconColorPicker", rgb,
                                        ImGuiColorEditFlags_PickerHueBar | ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoSidePreview |
                                            ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_NoAlpha)) {
                    ApplyMarkerStyle(s, s.markerScale,
                                     std::format("#{:02X}{:02X}{:02X}", static_cast<int>(std::lround(rgb[0] * 255)),
                                                 static_cast<int>(std::lround(rgb[1] * 255)), static_cast<int>(std::lround(rgb[2] * 255))));
                    s.pickerDirty = true;
                }
                ImGui::EndDisabled();
            }
            if (s.pickerDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                s.pickerDirty = false;
                persist = true;
            }

            ImGui::EndDisabled();
            if (widgets.Button((i18n::Text("Default") + "##iconStyleReset").c_str(), false, px, true, rowHeight)) {
                ApplyMarkerStyle(s, s.world->markerDefaultScale, s.world->markerDefaultColor);
                s.markerColorize = false;
                if (!s.world->settingsKey.empty())
                    Native("fullScreenMapSetSetting", nlohmann::json{{"markerWorld", s.world->settingsKey}, {"reset", true}}.dump());
            }
            ImGui::PopFont();
            if (persist) PersistMarkerStyle(s);
        }

        void DrawOptionsPanel(UiState& s, const MapState& model, const topo::Terrain* terrain, const std::string& terrainStatus,
                              const fusionui::FrameContext& f, bool hosted = false) {
            const OptionsWidgets widgets{hosted};
            const float px = hosted ? modern::theme::Scale() : Px(f);
            const float toolbarTop = f.height - BottomBarHeight();
            const float height = std::min(720 * px, std::max(0.0F, toolbarTop - 128 * px));
            auto config = *model.config;
            auto prefs = *model.preferences;
            bool configChanged = false, prefsChanged = false;
            const auto resetAll = [&] {
                ResetSettings(config);
                const nlohmann::json saved{{"mapMode", config.mapMode}, {"crt", config.crt}, {"crtCurve", config.crtCurve},
                    {"crtFlicker", config.crtFlicker}, {"scanlines", config.scanlines}, {"topoInterval", config.topoInterval},
                    {"topoRelief", config.topoRelief}, {"topoLight", config.topoLight}, {"topoContours", config.topoContours},
                    {"topoCoast", config.topoCoast}, {"topoUnderwater", config.topoUnderwater},
                    {"showReputation", config.showReputation}, {"cursorSpeed", config.cursorSpeed}};
                for (const auto& [key, value] : saved.items()) PersistSetting(key.c_str(), value);
                prefs = PreferencesState{};
                configChanged = prefsChanged = true;
            };
            if (hosted && settingsResetRequested.exchange(false)) resetAll();
            const bool directionalFocus = GImGui->ActiveId == 0 &&
                (!hosted || ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)) &&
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
            if (!hosted) {
                ImGui::SetNextWindowSize({720 * px, height});
                if (s.focusOptions) ImGui::SetNextWindowFocus();
            }
            if (hosted || panel::Begin("##mapOptions", {40 * px, toolbarTop - 16 * px}, {0, 1}, 720 * px, height, px)) {
                widgets.Heading(hosted ? "Fusion Map" : i18n::Text("MAP OPTIONS").c_str());
                ImGui::Dummy({0, 12 * px});
                const float bodyHeight = ImGui::GetContentRegionAvail().y - (hosted ? 8 * px : 0);
                ImGui::PushStyleColor(ImGuiCol_TableBorderLight, widgets.Edge());
                ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, {12 * px, 4 * px});
                if (ImGui::BeginTable("##optionCategories", 2, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_BordersInnerV |
                                     ImGuiTableFlags_NoPadOuterX)) {
                    ImGui::TableSetupColumn("Categories", ImGuiTableColumnFlags_WidthFixed, 180 * px);
                    ImGui::TableSetupColumn("Settings", ImGuiTableColumnFlags_WidthStretch);
                    ImGui::TableNextColumn();
                    if (ImGui::BeginChild("##optionsCategories", {0, bodyHeight}, ImGuiChildFlags_NavFlattened,
                                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                        if (hosted && s.focusOptions) ImGui::SetWindowFocus();
                        using Page = UiState::OptionsPage;
                        for (const auto& [label, page] : {std::pair{"Appearance", Page::Appearance}, {"Map layers", Page::Layers},
                                                         {"Nearby NPCs", Page::Actors}, {"Gameplay", Page::Gameplay}, {"Minimap", Page::Minimap}}) {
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
                        // Fusion Settings draws its own Reset all in the page header (RequestSettingsReset).
                        if (!hosted) {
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
                        if (f.device == fusionui::Device::Gamepad) {
                            ImGui::Dummy({0, 16 * px});
                            widgets.Note((i18n::Text("D-pad") + "\n" + i18n::Text("Left: categories") + "\n" + i18n::Text("Right: settings") + "\n" +
                                i18n::Text("Up / Down: move") + "\n" + i18n::Text("A: select   B: back")).c_str());
                        }
                    }
                    ImGui::EndChild();
                    ImGui::TableNextColumn();
                    ImGui::PushID(static_cast<int>(s.optionsPage));
                    if (ImGui::BeginChild("##optionsPage", {0, bodyHeight}, ImGuiChildFlags_NavFlattened)) {
                        if (focusSettings) {
                            if (hosted) ImGui::SetWindowFocus();
                            ImGui::SetKeyboardFocusHere();
                        }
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
                            SettingHelp(i18n::Text("Pip-Boy (realtime) raises your arm and shows the map on the Pip-Boy while you keep moving; in power armor the gauntlet opens with the map floating above it as a hologram. M again lowers it. Pip-Boy (standard) leaves M to the game, which opens the Pip-Boy on its MAP page.").c_str());
                            widgets.SubHeading(i18n::Text("Pip-Boy map zoom").c_str());
                            ImGui::BeginDisabled(prefs.mOpens != "pipboy");
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            float glanceZoom = static_cast<float>(6144.0 / prefs.glanceRange);
                            const bool zoomChanged = hosted ? modern::w::SliderFloat("##glanceZoom", glanceZoom, 0.375F, 3, "%.2fx") :
                                ImGui::SliderFloat("##glanceZoom", &glanceZoom, 0.375F, 3, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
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
                            ImGui::EndDisabled();
                            SettingHelp(i18n::Text("Indoors the realtime Pip-Boy map shows the colour render, like the full-screen map's Realistic style. Off: the local-map look.").c_str());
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
                            mOpensSelector();
                            widgets.SubHeading(i18n::Text("UI color").c_str());
                            if (ColorSourceSelector("##uiColorSource", prefs.uiColor, model)) prefsChanged = true;
                            if (const auto color = view::ParseColor(prefs.uiColor)) {
                                float rgb[3]{color->r / 255.0F, color->g / 255.0F, color->b / 255.0F};
                                ImGui::SetNextItemWidth(-FLT_MIN);
                                if (ImGui::ColorEdit3("##uiCustomColor", rgb, ImGuiColorEditFlags_NoAlpha)) {
                                    prefs.uiColor = std::format("#{:02X}{:02X}{:02X}", static_cast<int>(std::lround(rgb[0] * 255)),
                                        static_cast<int>(std::lround(rgb[1] * 255)), static_cast<int>(std::lround(rgb[2] * 255)));
                                    MapModel::Get().SetPreferences(prefs);
                                    s.uiColorDirty = true;
                                }
                            }
                            if (s.uiColorDirty && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                                s.uiColorDirty = false;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Text, borders, controls and highlights. HUD and Pip-Boy follow your game settings.").c_str());
                            widgets.SubHeading(i18n::Text("Location icons").c_str());
                            if (s.world && !s.world->settingsKey.empty()) {
                                if (hosted) widgets.Note(s.world->title.c_str());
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
                            if (widgets.Toggle(i18n::Text("Town names").c_str(), prefs.townNames, px)) {
                                prefs.townNames = !prefs.townNames;
                                prefsChanged = true;
                            }
                            SettingHelp(i18n::Text("Fully zoomed out, write the names of shown town and city markers under the region names.").c_str());
                            if (widgets.Toggle(i18n::Text("Show reputation").c_str(), config.showReputation, px)) {
                                config.showReputation = !config.showReputation;
                                configChanged = true;
                                PersistSetting("showReputation", config.showReputation);
                            }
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
                            for (const auto& [label, on] : {std::pair<const char*, bool*>{"Friendly / neutral", &prefs.friendly},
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
                            widgets.Note(i18n::Text("Only actors selected by the compass appear. Range and detection follow the game and your compass settings.").c_str());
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
                                const bool changed = hosted ? modern::w::SliderFloat("##value", current, min, max, format) :
                                    ImGui::SliderFloat("##value", &current, min, max, format, ImGuiSliderFlags_AlwaysClamp);
                                if (changed) {
                                    value = current;
                                    prefsChanged = true;
                                }
                                ImGui::PopID();
                                return changed;
                            };
                            double zoom = 4096.0 / prefs.minimapRange;
                            if (slider(i18n::Text("Zoom (larger = closer)").c_str(), zoom, 0.25F, 4, "%.2fx")) prefs.minimapRange = 4096.0 / zoom;
                            if (widgets.Button(i18n::Text("Zoom in").c_str(), false, px)) {
                                prefs.minimapRange = std::max(1024.0, prefs.minimapRange / 1.25);
                                prefsChanged = true;
                            }
                            ImGui::SameLine();
                            if (widgets.Button(i18n::Text("Zoom out").c_str(), false, px)) {
                                prefs.minimapRange = std::min(16384.0, prefs.minimapRange * 1.25);
                                prefsChanged = true;
                            }
                            ImGui::TextDisabled("%s", i18n::Format("Center to edge: {:.0f} game units", prefs.minimapRange).c_str());
                            slider(i18n::Text("Horizontal position (0 = left, 1 = right)").c_str(), prefs.minimapX, 0, 1, "%.2f");
                            slider(i18n::Text("Vertical position (0 = top, 1 = bottom)").c_str(), prefs.minimapY, 0, 1, "%.2f");
                            slider(i18n::Text("Size (pixels at 1080p)").c_str(), prefs.minimapSize, 160, 480, "%.0f px");
                            widgets.Note(i18n::Text("The player stays centered and faces up. Rendered scenery is fully revealed; outdoors it is limited to loaded cells. Marker layers and compass NPC filters still apply.").c_str());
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
                            if (!hosted && widgets.Button(i18n::Text("Exploration trail / playback").c_str(), s.trailPanel, px, true, 0, ImGui::GetContentRegionAvail().x)) {
                                s.trailPanel = true;
                                s.options = false;
                                s.activityPanel = false;
                                CloseActivityCard(s);
                            }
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
            if (!hosted) panel::End();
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

    void DrawMapSettings(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (s.revealOptionsFocus && frame.device == fusionui::Device::Gamepad) ImGui::SetNavCursorVisible(true);
        s.revealOptionsFocus = false;
        if (s.world != model.world) {
            s.world = model.world;
            if (s.world) {
                s.markerScale = s.world->markerScale;
                s.markerColor = s.world->markerColor;
                s.markerColorize = s.world->markerColorize;
            }
        }
        const float px = modern::theme::Scale();
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20 * px, 20 * px});
        if (ImGui::BeginChild("##mapSettings", {0, 0}, ImGuiChildFlags_AlwaysUseWindowPadding)) {
            const auto* terrain = topo::StyleIndex(model.config->mapMode) >= 0 ? client.Topography() : nullptr;
            DrawOptionsPanel(s, model, terrain, client.TerrainStatus(), frame, true);
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }

    void DrawOptions(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (!s.world || model.nuke->active) return;
        if (model.preferences->legend && !s.options) DrawLegend(s, model, frame);
        if (s.options) {
            const auto* terrain = client.Topography();
            DrawOptionsPanel(s, model, terrain, client.TerrainStatus(), frame);
        }
        if (s.trailPanel) DrawTrailControls(client, frame);
    }
}
