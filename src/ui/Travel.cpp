#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <charconv>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr const char* kDialog = "##travelConfirm";

        float Px(const fusionui::FrameContext&) { return fusionui::kit::UiScale(); }
        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }

        std::string Payload(const UiState::Travel& t) {
            nlohmann::json j{{"id", t.id}, {"ftAll", t.ftAll}, {"world", t.world}, {"interior", t.interior}, {"request", t.request}};
            std::uint32_t quote = 0;
            if (!t.quote.empty() && std::from_chars(t.quote.data(), t.quote.data() + t.quote.size(), quote).ec == std::errc{})
                j["quote"] = quote;
            return j.dump();
        }

        bool ValidQuote(const TravelQuote& q) {
            std::uint32_t token = 0;
            const auto [end, ec] = std::from_chars(q.quote.data(), q.quote.data() + q.quote.size(), token);
            return q.cost >= 0 && ec == std::errc{} && end == q.quote.data() + q.quote.size() && token != 0;
        }

        void TakeQuote(UiState& s, const MapState& model) {
            if (!model.travelQuote || model.travelQuote == s.seenQuote) return;
            s.seenQuote = model.travelQuote;
            const auto& q = *model.travelQuote;
            if (!s.world || q.world != s.world->id) return;
            if (!(model.preferences->paidTravel && !model.config->freeTravel) && !q.error.empty() && q.request == s.travelSequence) {
                ShowNotice(s, q.error);
                return;
            }
            if (!s.travel || q.request != s.travel->request) return;
            if (q.error.empty() && !ValidQuote(q)) return;
            s.travel->quote = q.error.empty() ? q.quote : std::string();
            s.travel->shown = model.travelQuote;
            s.travel->accepting = false;
            s.travel->focus = true;
        }

        // "[cap] 25", the cap icon at 1.1em.
        void CapsLine(const char* prefix, int amount, const char* suffix, ImFont* font, float size, ImU32 color) {
            ImGui::PushFont(font, size);
            const float gap = 8 * fusionui::kit::TextScale();
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, ImGui::GetStyle().ItemSpacing.y});
            if (prefix) {
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s", prefix);
                ImGui::SameLine();
            }
            const float icon = size * 1.1F;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::Dummy({icon, ImGui::GetTextLineHeight()});
            fusionui::icons::Draw(ImGui::GetWindowDrawList(), "ui_caps", {at.x + icon / 2, at.y + ImGui::GetTextLineHeight() / 2}, icon,
                               {color, color, color, color});
            ImGui::SameLine();
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%d", amount);
            if (suffix) {
                ImGui::SameLine();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s", suffix);
            }
            ImGui::PopStyleVar();
            ImGui::PopFont();
        }

        void Paragraph(ImFont* font, float size, ImU32 color, const std::string& text) {
            ImGui::PushFont(font, size);
            ImGui::PushTextWrapPos(0);
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(color), "%s", text.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopFont();
        }
    }

    void TravelTo(UiState& s, const MapState& model, const view::Marker& m, bool interior) {
        const auto& config = *model.config;
        if (!s.world || s.travel || !view::CanTravel(m, MakeVisibility(s, model), config.fastTravelAll, config.fastTravelAllowed))
            return;
        UiState::Travel request;
        request.id = m.id;
        request.world = s.world->id;
        request.destination = interior ? m.interior : m.name;
        request.ftAll = config.fastTravelAll;
        request.interior = interior;
        request.request = ++s.travelSequence;
        if (model.preferences->paidTravel && !model.config->freeTravel) {
            s.menu.reset();
            s.travel = request;
        }
        Native("fullScreenMapTravel", Payload(request));
    }

    void DrawTravel(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        TakeQuote(s, client.Model());
        if (!s.travel) {
            // Closed from outside (Esc, map hidden): drop the modal too.
            if (ImGui::IsPopupOpen(kDialog)) ImGui::ClosePopupToLevel(0, true);
            return;
        }

        auto& travel = *s.travel;
        const float px = Px(frame);
        const auto& fonts = theme::Fonts();
        if (!ImGui::IsPopupOpen(kDialog)) ImGui::OpenPopup(kDialog);
        ImGui::SetNextWindowPos({frame.width / 2, frame.height / 2}, ImGuiCond_Always, {0.5F, 0.5F});
        ImGui::SetNextWindowSize({std::min(480 * px, frame.width * 0.85F), 0});
        ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, IM_COL32(0, 0, 0, 140));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, theme::Fill(IM_COL32(24, 28, 29, 245)));
        ImGui::PushStyleColor(ImGuiCol_Border, fusionui::kit::Accent());
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {26 * px, 26 * px});
        ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1);
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 0);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {16 * px, 14 * px});
        bool close = false;
        if (ImGui::BeginPopupModal(kDialog, nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) {
            const auto* quote = travel.shown.get();
            const bool failed = quote && !quote->error.empty();
            const bool affordable = quote && !failed && quote->caps >= quote->cost;

            Paragraph(fonts.bold, Text(28), fusionui::kit::Accent(), i18n::Text("FAST TRAVEL"));
            Paragraph(fonts.regular, Text(20), theme::Ink(), travel.destination);
            if (!quote) Paragraph(fonts.regular, Text(34), fusionui::kit::Accent(), i18n::Text("Checking travel cost\xE2\x80\xA6"));
            else if (failed) Paragraph(fonts.regular, Text(34), fusionui::kit::Accent(), i18n::Text("Travel unavailable"));
            else CapsLine(nullptr, quote->cost, nullptr, fonts.regular, Text(34), fusionui::kit::Accent());
            if (quote && !failed) {
                const std::string note = (quote->discount ? i18n::Text("Travel Agent: 30% off.") + " " : std::string()) +
                                         (quote->differentRegion ? i18n::Text("Flat region fare: 150 caps before discounts.") + " " : std::string()) +
                                         i18n::Text("Charged on arrival.");
                Paragraph(fonts.regular, Text(15), theme::Secondary(), note);
                CapsLine(i18n::Text("You have ").c_str(), quote->caps, affordable ? nullptr : i18n::Text("\xE2\x80\x94 not enough caps").c_str(), fonts.regular, Text(20),
                         theme::Ink());
            } else if (failed) {
                Paragraph(fonts.regular, Text(20), theme::Ink(), quote->error);
            }

            const ImVec2 rule = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddLine(rule, {rule.x + ImGui::GetContentRegionAvail().x, rule.y}, theme::Edge());
            ImGui::Dummy({0, 0});
            ImGui::PushFont(fonts.regular, Text(18));
            const ImVec2 button{0, 36 * px};
            const bool pad = fusionui::kit::ActiveDevice() == FUSIONUI_DEVICE_GAMEPAD;
            const auto buttonWidth = [&](const char* label, std::uint32_t padButton) {
                const auto& style = ImGui::GetStyle();
                const float glyph = pad ? fusionui::kit::PadGlyphWidth(ImGui::GetFontSize() * 0.55F, padButton) + style.ItemInnerSpacing.x : 0;
                return ImGui::CalcTextSize(label).x + glyph + style.FramePadding.x * 2;
            };
            const auto cancelLabel = i18n::Text("Cancel"), travelLabel = i18n::Text("Travel");
            const float cancelW = buttonWidth(cancelLabel.c_str(), FUSIONUI_PAD_B), travelW = buttonWidth(travelLabel.c_str(), FUSIONUI_PAD_A);
            ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - cancelW - travelW - 16 * px);
            const bool canAccept = affordable && !travel.quote.empty() && !travel.accepting;
            const auto bordered = [&](const char* label, float width, bool enabled, std::uint32_t pad) {
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const bool pressed = theme::Button(label, {width, button.y}, enabled, pad);
                ImGui::GetWindowDrawList()->AddRect(at, {at.x + width, at.y + button.y}, theme::Edge());
                return pressed;
            };
            if (bordered(cancelLabel.c_str(), cancelW, true, FUSIONUI_PAD_B)) close = true;
            if (travel.focus && !affordable) ImGui::FocusItem();
            ImGui::SameLine();
            bool accept = bordered(travelLabel.c_str(), travelW, canAccept, FUSIONUI_PAD_A);
            if (travel.focus && affordable) ImGui::FocusItem();
            ImGui::PopFont();
            travel.focus = false;
            if (canAccept && (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)))
                accept = true;
            if (accept && canAccept) {
                travel.accepting = true;
                Native("fullScreenMapTravel", Payload(travel));
            }
            if (close) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(4);
        ImGui::PopStyleColor(3);
        if (close) s.travel.reset();
    }
}
