#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"
#include "ui/Theme.h"

#include "fusionui/Kit.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>

namespace fo76mm::ui {
    namespace {
        constexpr ImU32 kPanel = IM_COL32(0x17, 0x20, 0x21, 0xFF);
        constexpr ImU32 kButton = IM_COL32(0x24, 0x35, 0x37, 0xFF);
        constexpr ImU32 kButtonHot = IM_COL32(0x42, 0x5E, 0x60, 0xFF);
        ImU32 Gold() { return fusionui::kit::Accent(); }
        constexpr ImGuiWindowFlags kPlain = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                            ImGuiWindowFlags_NoBackground;

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }

        std::string Label(const RespawnState& data, const char* key, const char* fallback) {
            const auto found = data.labels.find(key);
            return found != data.labels.end() && !found->second.empty() ? found->second : fallback;
        }

        void Select(UiState& s, std::uint32_t id) {
            if (std::exchange(s.respawnSent, true)) return;
            Native("fullScreenMapRespawn", nlohmann::json{{"op", "select"}, {"id", id}}.dump());
        }

        bool Choice(const char* id, const std::string& label, float width, bool dim, bool focus, bool pad) {
            const auto& fonts = fo76mm::ui::theme::Fonts();
            const float size = Text(20), padding = Text(14);
            const ImVec2 extent = fonts.regular->CalcTextSizeA(size, FLT_MAX, width - 2 * padding, label.c_str());
            const ImVec2 at = ImGui::GetCursorScreenPos(), box{width, extent.y + 2 * padding};
            const bool pressed = ImGui::InvisibleButton(id, box, ImGuiButtonFlags_EnableNav);
            if (focus) {
                ImGui::FocusItem();
                ImGui::SetNavCursorVisible(pad);
            }
            const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            auto* list = ImGui::GetWindowDrawList();
            const ImVec2 max{at.x + box.x, at.y + box.y};
            const ImU32 alpha = dim ? 0x80 : 0xFF;
            const auto faded = [alpha](ImU32 c) { return (c & ~IM_COL32_A_MASK) | (alpha << IM_COL32_A_SHIFT); };
            list->AddRectFilled(at, max, faded(theme::Fill(hot ? kButtonHot : kButton, hot)));
            if (hot) list->AddRect({at.x - 1.5F, at.y - 1.5F}, {max.x + 1.5F, max.y + 1.5F}, Gold(), 0, 0, 3);
            else list->AddRect(at, max, faded(theme::Edge()));
            list->AddText(fonts.regular, size, {at.x + padding, at.y + padding}, faded(theme::Ink()), label.c_str(), nullptr, width - 2 * padding);
            return pressed;
        }

        void Sync(UiState& s, const MapState& model) {
            const auto& data = *model.respawn;
            if (data.sequence != s.respawnSeen) {
                s.respawnSeen = data.sequence;
                s.respawnSent = false;
                s.respawnNotices = data.notices;
                s.respawnNotice = Label(data, "$B21_RespawnBagNotice", "Your dropped junk remains at the death site.");
                s.focusRespawn = true;
                // Nothing that leaves the flow stays open under the choice.
                CloseGallery(s);
                CloseMissions(s);
                CloseActivityCard(s);
                s.travel.reset();
                s.menu.reset();
                s.pinEdit.reset();
                s.options = s.activityPanel = s.pinList = s.resultsOpen = false;
            }
            // B21RespawnNotice re-arms the choice (the chosen point was unavailable).
            if (data.notices != s.respawnNotices) {
                s.respawnNotices = data.notices;
                s.respawnNotice = data.notice;
                s.respawnSent = false;
            }
        }

        float MarkerRadius(const fusionui::FrameContext& frame) { return 13 * Px(frame); }

        const RespawnChoice* MarkerAt(const UiState& s, const RespawnState& data, float x, float y, float radius) {
            for (const auto& choice : data.choices) {
                if (!choice.onMap) continue;
                double sx = 0, sy = 0;
                view::MapToScreen(s.view, choice.px, choice.py, sx, sy);
                const double dx = sx - x, dy = sy - y;
                if (dx * dx + dy * dy <= (radius + 4) * (radius + 4)) return &choice;
            }
            return nullptr;
        }
    }

    bool RespawnActive(const MapState& model) { return model.respawn->active; }

    void CancelRespawn() { Native("fullScreenMapRespawn", R"({"op":"cancel"})"); }

    void DrawRespawn(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (!s.world || !model.respawn->active) return;
        Sync(s, model);
        const auto& data = *model.respawn;
        const float px = Px(frame), radius = MarkerRadius(frame);
        const bool pad = frame.device == fusionui::Device::Gamepad;

        // A click on the map picks the marker under it; any other click does nothing here.
        if (s.click) {
            if (const auto* choice = MarkerAt(s, data, s.click->x, s.click->y, radius)) Select(s, choice->id);
            s.click.reset();
        }

        ImGui::Begin("##canvas");
        {
            auto* list = ImGui::GetWindowDrawList();
            const auto& mouse = ImGui::GetIO().MousePos;
            const auto* hovered = ImGui::IsMousePosValid() ? MarkerAt(s, data, mouse.x, mouse.y, radius) : nullptr;
            for (const auto& choice : data.choices) {
                if (!choice.onMap) continue;
                double sx = 0, sy = 0;
                view::MapToScreen(s.view, choice.px, choice.py, sx, sy);
                const ImVec2 c{static_cast<float>(sx), static_cast<float>(sy)};
                list->AddCircleFilled(c, radius, Gold());
                list->AddCircle(c, radius, IM_COL32(0x11, 0x11, 0x11, 0xFF), 0, 2 * px);
                if (&choice == hovered) {
                    list->AddCircle(c, radius + 4 * px, Gold(), 0, 3 * px);
                    const auto& fonts = fo76mm::ui::theme::Fonts();
                    const float size = Text(18);
                    const ImVec2 extent = fonts.bold->CalcTextSizeA(size, FLT_MAX, 0, choice.name.c_str());
                    const ImVec2 at{c.x + radius + 8 * px, c.y - extent.y / 2};
                    list->AddRectFilled({at.x - 6 * px, at.y - 3 * px}, {at.x + extent.x + 6 * px, at.y + extent.y + 3 * px}, theme::Fill(kPanel));
                    list->AddText(fonts.bold, size, at, theme::Ink(), choice.name.c_str());
                }
            }
            const float reputation = frame.height / 1080.0F * s.interfaceScale;
            DrawReputation(list, client, {24 * px + 480.8F * reputation, frame.height - 24 * px}, reputation);
        }
        ImGui::End();

        const float width = 360 * px, padding = 28 * px;
        ImGui::SetNextWindowPos({frame.width - width, 0});
        ImGui::SetNextWindowSize({width, frame.height});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {padding, padding});
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {0, 8 * px});
        if (ImGui::Begin("##respawnChoices", nullptr, kPlain)) {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            const bool canFocus = !ImGui::IsWindowAppearing();
            const auto& fonts = fo76mm::ui::theme::Fonts();
            auto* list = ImGui::GetWindowDrawList();
            list->AddRectFilled({frame.width - width, 0}, {frame.width, frame.height}, theme::Fill(kPanel));
            const float inner = width - 2 * padding;

            std::string title = Label(data, "$B21_RespawnTitle", "Respawn");
            std::ranges::transform(title, title.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            ImGui::PushFont(fonts.bold, Text(32));
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Ink());
            ImGui::TextUnformatted(title.c_str());
            ImGui::PopFont();
            ImGui::Dummy({0, 8 * px});
            ImGui::PushFont(fonts.regular, Text(17));
            const float noticeTop = ImGui::GetCursorPosY();
            ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
            ImGui::TextUnformatted(s.respawnNotice.c_str());
            ImGui::PopTextWrapPos();
            ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(), noticeTop + 48 * px));
            ImGui::PopFont();
            ImGui::PopStyleColor();

            const bool focusFirst = canFocus && std::exchange(s.focusRespawn, false);
            for (std::size_t i = 0; i < data.choices.size(); ++i) {
                const auto& choice = data.choices[i];
                ImGui::PushID(static_cast<int>(choice.id));
                if (Choice("##choice", choice.name, inner, s.respawnSent, focusFirst && i == 0, pad)) Select(s, choice.id);
                ImGui::PopID();
            }
            ImGui::Dummy({0, 8 * px});
            if (Choice("##nearest", Label(data, "$B21_RespawnNearestSafe", "Use nearest safe location"), inner, false,
                       focusFirst && data.choices.empty(), pad))
                CancelRespawn();
            ImGui::NavMoveRequestTryWrapping(ImGui::GetCurrentWindow(), ImGuiNavMoveFlags_WrapY);
        }
        ImGui::End();
        ImGui::PopStyleVar(2);
    }
}
