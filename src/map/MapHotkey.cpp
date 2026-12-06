#include "pch.h"
#include "map/MapHotkey.h"
#include "map/MapBridge.h"
#include "map/MapMenuPolicy.h"
#include "map/MapRegistry.h"
#include "map/InteriorMap.h"
#include "map/RealtimePipboy.h"
#include "map/RealtimePipboyPolicy.h"
#include "fusionui/Keybindings.h"
#include "fusionframework/InputHandlers.h"
#include "ui/UiText.h"
#include <chrono>

namespace fo76mm {
    namespace {
        bool HasBlockingMenu() {
            auto* ui = RE::UI::GetSingleton();
            if (!ui) return false;
            std::vector<map_menu::OpenMenu> menus;
            for (const auto& menu : ui->menuStack) {
                if (!menu) continue;
                menus.push_back({menu->menuName.c_str(), menu->menuFlags.any(
                    RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kModal,
                    RE::UI_MENU_FLAGS::kUsesMenuContext, RE::UI_MENU_FLAGS::kInventoryItemMenu,
                    RE::UI_MENU_FLAGS::kUsesCursor)});
            }
            // itemMenuMode can remain nonzero with only passive HUDs on the stack.
            return map_menu::HasBlockingMenu(ui->menuMode, menus);
        }

        bool CanOpenMap() {
            auto* cm = RE::ControlMap::GetSingleton();
            return !MapBridge::Get().IsOpen() && (MapRegistry::Get().Current() || interior::Available()) && !(cm && cm->byTextEntryCount > 0) &&
                   !HasBlockingMenu();
        }

        constexpr float kStartHoldSecs = 1.0F;

        // A Start hold we took from the game: every event of it, up to the release, is ours.
        struct StartHold {
            bool active = false;
            bool opened = false;
        } startHold;

        bool IsStart(const RE::InputEvent& e, const RE::ButtonEvent& button) {
            return e.device == RE::INPUT_DEVICE::kGamepad && button.GetBSButtonCode() == RE::BS_BUTTON_CODE::kStart;
        }

        void OnStart(const RE::ButtonEvent& e) {
            if (e.QJustPressed()) {
                startHold = {true, false};
                return;
            }
            if (!startHold.active) return;
            if (e.value == 0.0F) {
                startHold.active = false;
                // The pause menu vanilla would have opened on the press.
                if (!startHold.opened)
                    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage("PauseMenu", RE::UI_MESSAGE_TYPE::kShow);
                return;
            }
            if (startHold.opened || e.QHeldDownSecs() < kStartHoldSecs) return;
            startHold.opened = true;
            if (!CanOpenMap() || realtime_pipboy::HandleMapKey()) return;
            MapBridge::Get().Input("device");
            MapBridge::Get().Toggle();
        }
    }

    MapHotkey* MapHotkey::GetSingleton() {
        static MapHotkey instance;
        return &instance;
    }

    void MapHotkey::Register() {
        auto* mc = RE::MenuControls::GetSingleton();
        if (!mc) { spdlog::warn("MapHotkey: MenuControls null"); return; }
        static bool registered = false;
        if (!registered) {
            registered = true;
            fusionframework::input::RegisterFront(GetSingleton());
            spdlog::info("MapHotkey registered (M)");
            fusionui::keys::Register("FusionMap", "Fusion Map", [] {
                return std::vector<fusionui::keys::Binding>{
                    {"map", "Open map", "", 50, 0, false, {"Gameplay"}, "press", i18n::Text("Full screen, Pip-Boy (realtime) or the standard Pip-Boy, per Map Options -> M opens. Eligible map pack; no text entry or blocking menus.")},
                    {"mapHold", "Open map", "", 270, 0, false, {"Gameplay"}, "hold 1s", i18n::Text("Full screen or Pip-Boy (realtime), per Map Options -> M opens (full screen when M opens the standard Pip-Boy). Short Start opens Pause on release.")},
                    {"closeMap", "Close full-screen map", "", 50, 0, false, {"Full-screen map"}, "press"},
                    {"closeMapPad", "Close full-screen map", "", 277, 0, false, {"Full-screen map"}, "press"}
                };
            });
        }
    }

    bool MapHotkey::ShouldHandleEvent(const RE::InputEvent* e) {
        if (!e || e->eventType != RE::INPUT_EVENT_TYPE::kButton) {
            return false;
        }
        auto* button = e->As<RE::ButtonEvent>();
        if (!button) return false;
        if (realtime_pipboy::Raised() && realtime_pipboy::OnUserEvent(button->QUserEvent().c_str()) != realtime_pipboy::ButtonUse::Pass)
            return true;
        // Where the map can't open, Start stays the game's plain pause button.
        if (IsStart(*e, *button)) return startHold.active || (button->QJustPressed() && CanOpenMap());
        // While the map is open FusionUI owns input; the map client closes itself on M / B.
        if (MapBridge::Get().IsOpen()) return false;
        // On a pad only the Start hold opens the map: View is FO4's first/third-person toggle.
        if (e->device != RE::INPUT_DEVICE::kKeyboard || button->GetBSButtonCode() != RE::BS_BUTTON_CODE::kM) return false;
        // M always lowers a raised arm, wherever the player has walked to.
        if (realtime_pipboy::Raised()) return true;
        // M is the game's own Pip-Boy map key: leave it to the game.
        if (MapBridge::Get().OpensStandardPipboy()) return false;
        const auto reject = [&](const char* reason) {
            if (button->QJustPressed()) {
                auto* control = RE::ControlMap::GetSingleton();
                auto* ui = RE::UI::GetSingleton();
                auto* player = RE::PlayerCharacter::GetSingleton();
                auto* cell = player ? player->GetParentCell() : nullptr;
                std::string menus;
                if (ui) {
                    for (const auto& menu : ui->menuStack) {
                        if (!menu) continue;
                        if (!menus.empty()) menus += ',';
                        menus += std::format("{}(flags={:08X})", menu->menuName.c_str(), menu->menuFlags.underlying());
                    }
                }
                spdlog::info("map hotkey ignored: {} (cell={:08X}, flags={:04X}, text={}, menu={}, item={}, menus=[{}])",
                    reason, cell ? cell->GetFormID() : 0, cell ? cell->cellFlags.underlying() : 0,
                    control ? static_cast<int>(control->byTextEntryCount) : 0,
                    ui ? ui->menuMode : 0, ui ? ui->itemMenuMode.load_unchecked() : 0, menus);
            }
            return false;
        };
        if (!MapRegistry::Get().Current() && !interior::Available()) return reject("no eligible map for this cell");

        auto* cm = RE::ControlMap::GetSingleton();
        if (cm && cm->byTextEntryCount > 0) return reject("text entry active");
        if (HasBlockingMenu()) return reject("blocking menu active");
        return true;
    }

    void MapHotkey::OnButtonEvent(const RE::ButtonEvent* e) {
        if (!e) return;
        if (realtime_pipboy::OnButton(*e)) {
            const_cast<RE::ButtonEvent*>(e)->disabled = true;
            return;
        }
        if (IsStart(*e, *e)) {
            const_cast<RE::ButtonEvent*>(e)->disabled = true;
            OnStart(*e);
            return;
        }
        if (!e->QJustPressed()) return;
        if (e->GetBSButtonCode() != RE::BS_BUTTON_CODE::kM) return;
        const_cast<RE::ButtonEvent*>(e)->disabled = true;

        using clock = std::chrono::steady_clock;
        static auto lastToggle = clock::time_point{};
        const auto now = clock::now();
        if (now - lastToggle < std::chrono::milliseconds(250)) return;
        lastToggle = now;
        if (realtime_pipboy::Raised()) {
            realtime_pipboy::HandleMapKey();
            return;
        }

        // Leave M alone while the user is typing or any blocking menu is up.
        auto* cm = RE::ControlMap::GetSingleton();
        if (cm && cm->byTextEntryCount > 0) return;
        if (HasBlockingMenu()) return;

        if (MapRegistry::Get().Current() || interior::Available()) {
            if (realtime_pipboy::HandleMapKey()) return;
            MapBridge::Get().Input(e->device == RE::INPUT_DEVICE::kGamepad ? "device" : "keyboard");
            MapBridge::Get().Toggle();
        }
    }
}
