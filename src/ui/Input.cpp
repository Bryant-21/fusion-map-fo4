#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "fusionui/Keybindings.h"
#include "fusionui/Kit.h"
#include "core/PadCursor.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Views.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace fo76mm::ui {
    namespace {
        constexpr double kKeyZoom = 1.15;
        // Pip-Boy: zoom per second at full right-stick tilt, and the cursor margin (share of the shorter side) that pans.
        constexpr double kStickZoom = 3.0;
        constexpr float kPanEdge = 0.06F;
        // The pad cursor reaches the top and bottom bars; only its tip stays on screen.
        constexpr float kCursorMargin = 2;

        fusionui::core::PadCursorTuning Tuning() {
            const auto& pad = fusionui::kit::PadTuning();
            return {pad.deadzone, pad.cursorSpeed, pad.panSpeed, pad.exponent};
        }

        bool Pressed(ImGuiKey key) { return ImGui::IsKeyPressed(key, false); }

        // The keyboard map key, as rebound on the Keybindings page, with its modifiers.
        bool MapKeyDown() {
#ifdef FUSIONMAP_PREVIEW
            return ImGui::IsKeyDown(ImGuiKey_M);
#else
            const auto [key, modifiers] = fusionui::keys::CurrentHotkey("FusionMap", "OpenMapKey");
            const auto down = [](int vk) { return (::GetAsyncKeyState(vk) & 0x8000) != 0; };
            if (key <= 0 || key >= 256 || !down(key)) return false;
            return !modifiers || modifiers == ((down(VK_SHIFT) ? 1 : 0) | (down(VK_CONTROL) ? 2 : 0) | (down(VK_MENU) ? 4 : 0));
#endif
        }

        // Keyboard or D-pad navigation is walking a panel, so arrows and Space belong to it.
        bool Navigating() { return GImGui->NavCursorVisible && GImGui->NavId != 0; }

        void BeginPadFrame(UiState& s) {
            // The release always follows its press, even if the device changed in between.
            if (s.padClick && !ImGui::IsKeyDown(ImGuiKey_GamepadFaceDown)) {
                ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, false);
                s.padClick = false;
            }
            // Programmatic focus hides the nav cursor on the next frame, before A chooses nav or pointer input.
            if (s.revealOptionsFocus) ImGui::SetNavCursorVisible(true);
            s.revealOptionsFocus = false;
        }

        // A activates a nav-focused item through ImGui; otherwise it clicks at the cursor like the mouse.
        void PadClick(UiState& s) {
            if (!Pressed(ImGuiKey_GamepadFaceDown) || s.capturingKey || Navigating()) return;
            ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            s.padClick = true;
        }
    }

    void UpdatePipboyInput(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        BeginPadFrame(s);
        s.padCursor = false;
        if (frame.device != fusionui::Device::Gamepad) return;
        const auto tuning = Tuning();
        // The left stick moves the Pip-Boy's cursor: pointing leaves the panel walk, so A clicks at the cursor
        // instead of activating the item a just-opened menu focused (its Fast Travel).
        if (fusionui::core::Deadzone(frame.leftStickX, tuning.deadzone) != 0 || fusionui::core::Deadzone(frame.leftStickY, tuning.deadzone) != 0)
            ImGui::SetNavCursorVisible(false);
        if (!s.world || s.travel || s.nukeCandidate || ModalOpen(s)) return;
        const float dt = ImGui::GetIO().DeltaTime;
        const auto vp = ViewportOf(frame);
        const bool onMap = frame.cursorX >= 0 && frame.cursorY >= 0 && frame.cursorX < frame.width && frame.cursorY < frame.height;
        if (!s.options) {
            // Like the Pip-Boy's own map: the right stick zooms, the left stick moves the game's cursor and pans
            // once that cursor reaches an edge.
            const float zoom = fusionui::core::Deadzone(frame.rightStickY, tuning.deadzone);
            if (zoom != 0)
                view::ZoomAt(s.view, std::pow(kStickZoom, zoom * dt), onMap ? frame.cursorX : vp.width / 2,
                             onMap ? frame.cursorY : vp.height / 2, vp, s.world->mapW, s.world->mapH);
            const float edge = kPanEdge * std::min(frame.width, frame.height);
            const float x = fusionui::core::Deadzone(frame.leftStickX, tuning.deadzone);
            const float y = fusionui::core::Deadzone(frame.leftStickY, tuning.deadzone);
            const float panX = (x < 0 && frame.cursorX <= edge) || (x > 0 && frame.cursorX >= frame.width - edge) ? x : 0;
            const float panY = (y > 0 && frame.cursorY <= edge) || (y < 0 && frame.cursorY >= frame.height - edge) ? y : 0;
            if (panX != 0 || panY != 0) {
                const float scale = std::max(1.0F, frame.height / 1080.0F);
                s.view.tx -= panX * tuning.panSpeed * scale * dt;
                s.view.ty += panY * tuning.panSpeed * scale * dt;
                view::Clamp(s.view, vp, s.world->mapW, s.world->mapH);
            }
        }
        PadClick(s);
    }

    void PublishPipboyInput(MapClient& client) {
        auto& s = client.State();
        s.pipboyInput.typing = ImGui::GetIO().WantTextInput;
        s.pipboyInput.back = OpenOverlays(s) > 0 || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        s.pipboyInput.navigating = Navigating();
        s.pipboyInput.binding = s.capturingKey;
    }

    void UpdatePadInput(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        auto& io = ImGui::GetIO();
        BeginPadFrame(s);
        if (frame.device != fusionui::Device::Gamepad) {
            s.padCursor = false;
            return;
        }
        if (!s.world) return;
        const auto tuning = Tuning();
        const float dt = io.DeltaTime;
        if (!s.padCursor) {
            // Start where the mouse was, or at the centre when the game cursor is parked outside the map area.
            const auto at = fusionui::core::ClampCursor({frame.cursorX, frame.cursorY}, {frame.width, frame.height}, kCursorMargin, kCursorMargin);
            const bool parked = at.x != frame.cursorX || at.y != frame.cursorY;
            s.padCursor = true;
            s.padX = parked ? frame.width / 2 : at.x;
            s.padY = parked ? frame.height / 2 : at.y;
        }
        // Right stick moves the cursor, left stick pans. Speeds are per 1080 lines so they feel the same at any resolution.
        const float scale = std::max(1.0F, frame.height / 1080.0F);
        const float cursorSpeed = tuning.cursorSpeed * fusionui::common::PointerMultiplier() * scale;
        const auto velocity = fusionui::core::StickVelocity({frame.rightStickX, frame.rightStickY}, cursorSpeed, tuning);
        if (velocity.x != 0 || velocity.y != 0) {
            const auto pos = fusionui::core::ClampCursor({s.padX + velocity.x * dt, s.padY + velocity.y * dt},
                                                      {frame.width, frame.height}, kCursorMargin, kCursorMargin);
            s.padX = pos.x;
            s.padY = pos.y;
            fusionui::SetCursor(pos.x, pos.y);
            ImGui::SetNavCursorVisible(false);
        }
        if (s.travel || s.nukeCandidate || ModalOpen(s)) return;

        const float panX = fusionui::core::Deadzone(frame.leftStickX, tuning.deadzone);
        const float panY = fusionui::core::Deadzone(frame.leftStickY, tuning.deadzone);
        if (!s.options && (panX != 0 || panY != 0)) {
            s.view.tx -= panX * tuning.panSpeed * scale * dt;
            s.view.ty += panY * tuning.panSpeed * scale * dt;
            view::Clamp(s.view, ViewportOf(frame), s.world->mapW, s.world->mapH);
        }
        PadClick(s);
    }

    void HandleShortcuts(MapClient& client, const fusionui::FrameContext& frame, int overlaysBefore) {
        auto& s = client.State();
        const auto& model = client.Model();
        if (s.capturingKey) {
            // The captured key may be the map's own: it closes nothing until it was seen up again.
            s.toggleArmed = s.startArmed = false;
            return;
        }
        const bool typing = ImGui::GetIO().WantTextInput;
        // ImGui shows its nav cursor on the very arrow press we read here, so only a walk that was
        // already under way (D-pad, Tab, a focused panel) owns the arrows.
        const bool walking = s.navWalking;
        s.navWalking = Navigating();

        // Esc / B close the topmost overlay first, unless a button already closed one this frame.
        const bool back = Pressed(ImGuiKey_Escape) || Pressed(ImGuiKey_GamepadFaceRight);
        const bool popupWasOpen = s.popupOpenLastFrame;
        s.popupOpenLastFrame = ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);
        // ImGui dismisses popups before this frame draws; Back must not also dismiss their parent panel.
        if (back && popupWasOpen) return;
        if (back && s.options && GImGui->ActiveIdPreviousFrame != 0) return;
        if (back && overlaysBefore > 0) {
            if (OpenOverlays(s) == overlaysBefore) CloseTopOverlay(s);
            return;
        }
        // In the Pip-Boy, Back with nothing open and M / View belong to the Pip-Boy.
        const bool pipboy = client.IsPipboy();
        // The map key toggles the map like it opens it; it is text while a field has focus. The press that opened the map
        // reaches its first frames, so it must not close it again. View stays FO4's camera toggle; B closes.
        if (s.armedShow != model.showCount) {
            s.armedShow = model.showCount;
            s.toggleArmed = false;
            s.startArmed = false;
        }
        const bool mapKey = MapKeyDown();
        const bool toggled = !pipboy && s.toggleArmed && mapKey && !typing;
        s.toggleArmed = !mapKey;
        if (!ImGui::IsKeyDown(ImGuiKey_GamepadStart)) s.startArmed = true;
        // During a Tales respawn choice, back and close take the nearest safe location; Tales then closes the map.
        if ((back && !pipboy) || toggled) {
            if (RespawnActive(model)) CancelRespawn();
            else if (back && DestinationPickActive(model)) CancelDestinationPick();
            else Native("fullScreenMapClose");
            return;
        }
        if (RespawnActive(model)) return;
        // While travel asks for confirmation, or a modal is up, only its own buttons, back and close act.
        if (typing || s.travel || !s.world || ModalOpen(s)) return;
        if (s.options) {
            if ((s.startArmed && Pressed(ImGuiKey_GamepadStart)) || Pressed(ImGuiKey_O)) ToggleOptions(s);
            return;
        }

        const auto vp = ViewportOf(frame);
        const bool navigating = walking && Navigating();
        if (Pressed(ImGuiKey_GamepadFaceUp) || (Pressed(ImGuiKey_Space) && !navigating)) CenterPlayer(s, model, vp);
        if (Pressed(ImGuiKey_GamepadL2) || Pressed(ImGuiKey_Comma) || (Pressed(ImGuiKey_LeftArrow) && !navigating))
            CycleWorld(s, model, -1);
        if (Pressed(ImGuiKey_GamepadR2) || Pressed(ImGuiKey_Period) || (Pressed(ImGuiKey_RightArrow) && !navigating))
            CycleWorld(s, model, 1);
        // An interior has no other maps, so the triggers are free for its floors.
        if (Pressed(ImGuiKey_GamepadL2) || (Pressed(ImGuiKey_PageDown) && !navigating)) StepFloor(model, "down");
        if (Pressed(ImGuiKey_GamepadR2) || (Pressed(ImGuiKey_PageUp) && !navigating)) StepFloor(model, "up");
        if (Pressed(ImGuiKey_Home) && !navigating) StepFloor(model, "all");
        const bool picking = DestinationPickActive(model);
        if (!picking && (Pressed(ImGuiKey_GamepadFaceLeft) || Pressed(ImGuiKey_E))) ToggleActivities(s, model);
        // ↑ expands World Activity, ↓ collapses then closes it. While a panel is being walked, arrows move focus.
        if (!picking && !navigating && Pressed(ImGuiKey_UpArrow)) ExpandActivities(s, true);
        if (!picking && !navigating && Pressed(ImGuiKey_DownArrow)) ExpandActivities(s, false);
        const bool arrow = Pressed(ImGuiKey_LeftArrow) || Pressed(ImGuiKey_RightArrow) || Pressed(ImGuiKey_UpArrow) ||
                           Pressed(ImGuiKey_DownArrow);
        if (arrow && !navigating) {
            ImGui::SetNavCursorVisible(false);
            s.navWalking = false;
        }
        if (!picking && ((s.startArmed && Pressed(ImGuiKey_GamepadStart)) || Pressed(ImGuiKey_O))) ToggleOptions(s);
        if (Pressed(ImGuiKey_L) && !pipboy && !picking) ToggleLocations(s, true);
        if (Pressed(ImGuiKey_T) && !pipboy && !picking) OpenPhotoMode(s, model);

        const bool zoomIn = Pressed(ImGuiKey_GamepadR1) || Pressed(ImGuiKey_Equal) || Pressed(ImGuiKey_KeypadAdd);
        const bool zoomOut = Pressed(ImGuiKey_GamepadL1) || Pressed(ImGuiKey_Minus) || Pressed(ImGuiKey_KeypadSubtract);
        if (zoomIn != zoomOut && !s.nukeCandidate) {
            const auto& mouse = ImGui::GetIO().MousePos;
            const bool onScreen = ImGui::IsMousePosValid() && mouse.x >= 0 && mouse.y >= 0 && mouse.x < frame.width &&
                                  mouse.y < frame.height;
            view::ZoomAt(s.view, zoomIn ? kKeyZoom : 1 / kKeyZoom, onScreen ? mouse.x : vp.width / 2,
                         onScreen ? mouse.y : vp.height / 2, vp, s.world->mapW, s.world->mapH);
        }

        const bool dpad = Pressed(ImGuiKey_GamepadDpadUp) || Pressed(ImGuiKey_GamepadDpadDown) ||
                          Pressed(ImGuiKey_GamepadDpadLeft) || Pressed(ImGuiKey_GamepadDpadRight);
        // After ImGui's own nav update: a press that found nothing to move from starts in the bottom bar.
        // Focus can linger on a closed window (the marker menu) or one without nav items.
        const auto* nav = GImGui->NavWindow;
        const bool nothingToMove = !nav || !nav->Active || (nav->RootWindow->Flags & ImGuiWindowFlags_NoNav) || GImGui->NavId == 0;
        // The bottom bar focuses its first button while it draws.
        if (dpad && nothingToMove) s.focusBottomBar = true;
    }

    void DrawCursor(MapClient& client, const fusionui::FrameContext& frame) {
        const auto& s = client.State();
        auto& io = ImGui::GetIO();
        const bool aiming = client.Model().nuke->active && !s.nukeCandidate;  // the crosshair is the cursor
        // Mouse users get the same arrow instead of ImGui's software cursor, wherever the runtime asked for one.
        const bool mouseCursor = io.MouseDrawCursor;
        io.MouseDrawCursor = false;
        if (aiming) return;
        ImVec2 tip;
        if (frame.device == fusionui::Device::Gamepad) {
            if (!s.padCursor) return;
            tip = {s.padX, s.padY};
        } else {
            if (!mouseCursor || !ImGui::IsMousePosValid()) return;
            tip = io.MousePos;
        }
        const float px = fusionui::kit::UiScale();
        const ImVec2 origin{tip.x - 1.5F * px, tip.y - 1.5F * px};
        const ImVec2 points[]{{origin.x + 1.5F * px, origin.y + 1.5F * px},
                              {origin.x + 46 * px, origin.y + 27 * px},
                              {origin.x + 32 * px, origin.y + 33 * px},
                              {origin.x + 26 * px, origin.y + 46 * px}};
        auto* list = ImGui::GetForegroundDrawList();
        list->AddConcavePolyFilled(points, 4, fusionui::kit::Accent());
        list->AddPolyline(points, 4, fusionui::kit::theme::DarkOnGold, ImDrawFlags_Closed, 3 * px);
    }
}
