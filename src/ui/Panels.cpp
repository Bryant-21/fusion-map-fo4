#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Panels.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"

#include <imgui_internal.h>

#include <algorithm>

namespace fo76mm::ui::panel {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr ImU32 kToggleOff = IM_COL32(0x89, 0x92, 0x94, 0xFF);

        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }
    }

    bool Begin(const char* id, ImVec2 pos, ImVec2 pivot, float width, float maxHeight, float px, ImGuiWindowFlags extra) {
        ImGui::SetNextWindowPos(pos, ImGuiCond_Always, pivot);
        ImGui::SetNextWindowSizeConstraints({width, 0}, {width, maxHeight});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::WindowFill());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20 * px, 20 * px});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
        const auto decoration = extra & ImGuiWindowFlags_AlwaysVerticalScrollbar ?
            ImGuiWindowFlags_NoDecoration & ~ImGuiWindowFlags_NoScrollbar : ImGuiWindowFlags_NoDecoration;
        const bool open = ImGui::Begin(id, nullptr, decoration | ImGuiWindowFlags_NoMove |
                                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize | extra);
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor();
        const ImVec2 at = ImGui::GetWindowPos();
        if (theme::Fo76()) ImGui::GetWindowDrawList()->AddRectFilled(at, {at.x + ImGui::GetWindowWidth(), at.y + 3 * px}, fusionui::kit::Accent());
        else theme::Frame();
        ImGui::PushFont(theme::Fonts().regular, Text(18));
        return open;
    }

    void End() {
        ImGui::PopFont();
        ImGui::End();
    }

    void Heading(const char* text) {
        ImGui::PushFont(theme::Fonts().bold, Text(26));
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent()), "%s", theme::Caption(text).c_str());
        ImGui::PopFont();
    }

    void SubHeading(const char* text) {
        ImGui::Dummy({0, Text(20) * 0.5F});
        ImGui::PushFont(nullptr, Text(20));
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Ink()), "%s", text);
        ImGui::PopFont();
        ImGui::Dummy({0, 2});
    }

    void Note(const char* text) {
        ImGui::PushFont(nullptr, Text(15));
        ImGui::PushTextWrapPos(0);
        ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Secondary()), "%s", text);
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
    }

    bool Button(const char* caption, bool on, float px, bool enabled, float height, float width) {
        const std::string shown = theme::Caption(caption);
        const char* label = shown.c_str();
        const auto& style = ImGui::GetStyle();
        const float wrap = width > 0 ? width - style.FramePadding.x * 2 : 0;
        const ImVec2 text = ImGui::CalcTextSize(label, nullptr, true, wrap > 0 ? wrap : -1.0F);
        const ImVec2 size{width > 0 ? width : text.x + style.FramePadding.x * 2,
                          std::max(height > 0 ? height : 36 * px, text.y + style.FramePadding.y * 2)};
        const ImVec2 at = ImGui::GetCursorScreenPos();
        if (!enabled) ImGui::BeginDisabled();
        const bool pressed = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
        if (!enabled) ImGui::EndDisabled();
        const bool gold = enabled && (on || ImGui::IsItemHovered() || fusionui::kit::ItemNavFocused() || ImGui::IsItemActive());
        auto* list = ImGui::GetWindowDrawList();
        const ImVec2 max{at.x + size.x, at.y + size.y};
        if (gold) theme::Plate(list, at, max);
        list->AddRect(at, max, theme::Edge());
        const ImU32 color = !enabled ? theme::Disabled : gold ? theme::OnPlate() : theme::Ink();
        const char* end = ImGui::FindRenderedTextEnd(label);
        if (wrap <= 0) list->AddText({at.x + style.FramePadding.x, at.y + (size.y - text.y) / 2}, color, label, end);
        else {
            float y = at.y + (size.y - text.y) / 2;
            for (const char* line = label; line < end; y += ImGui::GetFontSize()) {
                const char* stop = ImGui::GetFont()->CalcWordWrapPosition(ImGui::GetFontSize(), line, end, wrap);
                list->AddText({at.x + (size.x - ImGui::CalcTextSize(line, stop).x) / 2, y}, color, line, stop);
                for (line = stop; line < end && *line == ' '; ++line) {}
            }
        }
        return pressed && enabled;
    }

    bool Toggle(const char* label, bool on, float px) {
        ImGui::PushFont(nullptr, Text(19));
        const char* box = on ? "\xE2\x96\xA0" : "\xE2\x96\xA1";
        const float boxWidth = ImGui::CalcTextSize(box).x + 12 * px;
        const ImVec2 text = ImGui::CalcTextSize(label, nullptr, true);
        const ImVec2 size{ImGui::GetContentRegionAvail().x, text.y + 16 * px};
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton(label, size, ImGuiButtonFlags_EnableNav);
        auto* list = ImGui::GetWindowDrawList();
        if (fusionui::kit::ItemNavFocused()) list->AddRect(at, {at.x + size.x, at.y + size.y}, fusionui::kit::Accent());
        const float y = at.y + 8 * px;
        list->AddText({at.x, y}, on ? fusionui::kit::Accent() : theme::Muted(kToggleOff), box);
        list->AddText({at.x + boxWidth, y}, on ? theme::Ink() : theme::Muted(kToggleOff), label, ImGui::FindRenderedTextEnd(label));
        ImGui::PopFont();
        return pressed;
    }

    void CardRule(float px) {
        ImGui::Dummy({0, 4 * px});
        const ImVec2 at = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(at, {at.x + ImGui::GetContentRegionAvail().x, at.y}, theme::Edge());
        ImGui::Dummy({0, 10 * px});
    }

    bool ListRow(const char* label, float px) {
        const float width = ImGui::GetContentRegionAvail().x;
        ImGui::PushFont(theme::Fonts().regular, Text(20));
        const ImVec2 text = ImGui::CalcTextSize(label);
        const ImVec2 size{width, text.y + 24 * px};
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const bool pressed = ImGui::InvisibleButton("##row", size, ImGuiButtonFlags_EnableNav);
        auto* list = ImGui::GetWindowDrawList();
        const ImVec2 max{at.x + size.x, at.y + size.y};
        const bool hot = ImGui::IsItemHovered() || fusionui::kit::ItemNavFocused();
        if (hot) theme::RowHover(list, at, max);
        list->AddLine({at.x, max.y - 1}, {max.x, max.y - 1}, theme::Edge());
        list->AddText({at.x + 8 * px, at.y + 12 * px}, theme::RowInk(hot, theme::Ink()), label);
        ImGui::PopFont();
        return pressed;
    }
}
