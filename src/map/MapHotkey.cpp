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

        const char* WhyMapCantOpen() {
            auto* cm = RE::ControlMap::GetSingleton();
            if (MapBridge::Get().IsOpen()) return "map already open";
            if (!MapRegistry::Get().Current() && !interior::Available()) return "no eligible map for this cell";
            if (cm && cm->byTextEntryCount > 0) return "text entry active";
            if (HasBlockingMenu()) return "blocking menu active";
            return nullptr;
        }

        bool CanOpenMap() { return !WhyMapCantOpen(); }

        void LogIgnored(const char* reason) {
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

        constexpr float kStartHoldSecs = 1.0F;

        constexpr int kStart = 270;
        constexpr int kM = 'M';

        // A press of the map button we took from the game: every event of it, up to the release, is ours.
        struct MapPress {
            int key = 0;
            bool opened = false;
            bool raisedGlance = false;  // this press raised the realtime Pip-Boy
        } mapPress;

        // In fusionui::keys::Hotkey codes.
        int KeyOf(const RE::ButtonEvent& e) {
            switch (e.device.get()) {
            case RE::INPUT_DEVICE::kGamepad: return fusionui::keys::FromGamepadMask(static_cast<unsigned int>(e.idCode));
            case RE::INPUT_DEVICE::kMouse: return 256 + static_cast<int>(e.idCode);
            case RE::INPUT_DEVICE::kKeyboard: return static_cast<int>(e.idCode);
            default: return 0;
            }
        }

        int HeldModifiers() {
            const auto held = [](int vk) { return (::GetAsyncKeyState(vk) & 0x8000) != 0; };
            return (held(VK_SHIFT) ? 1 : 0) | (held(VK_CONTROL) ? 2 : 0) | (held(VK_MENU) ? 4 : 0);
        }

        bool Presses(const char* id, int key) {
            const auto [bound, modifiers] = fusionui::keys::CurrentHotkey("FusionMap", id);
            // A key bound without modifiers still works with Shift held, so the map opens while sprinting.
            return bound && key == bound && (!modifiers || modifiers == HeldModifiers());
        }

        bool TakesMapPress(const RE::ButtonEvent& e) {
            const int key = KeyOf(e);
            if (e.QJustPressed()) {
                const bool pad = Presses("OpenMap", key);
                // Standard mode leaves the keyboard key to the game, which opens the Pip-Boy on its MAP page.
                const bool keyboard = !pad && Presses("OpenMapKey", key) && !MapBridge::Get().OpensStandardPipboy();
                const char* why = (pad || keyboard) && !realtime_pipboy::Raised() ? WhyMapCantOpen() : nullptr;
                // Where the map can't open, the button keeps its game action.
                if ((pad || keyboard) && !why) mapPress = {key};
                else if (mapPress.key == key) mapPress = {};
                if (keyboard && why && !MapBridge::Get().IsOpen()) LogIgnored(why);
            }
            return key && mapPress.key == key;
        }

        // Map Options -> Pip-Boy map: Hold. The glance is up only while the map key is.
        bool HoldsGlance() { return MapBridge::Get().OpensPipboy() && MapBridge::Get().GlanceHold(); }

        void OpenMap(const RE::ButtonEvent& e) {
            if (realtime_pipboy::Raised()) {
                realtime_pipboy::HandleMapKey();
                return;
            }
            if (!CanOpenMap() || realtime_pipboy::HandleMapKey()) return;
            MapBridge::Get().Input(e.device == RE::INPUT_DEVICE::kGamepad ? "device" : "keyboard");
            MapBridge::Get().Toggle();
        }

        void OpenOnce(const RE::ButtonEvent& e) {
            const bool wasRaised = realtime_pipboy::Raised();
            mapPress.opened = true;
            OpenMap(e);
            mapPress.raisedGlance = !wasRaised && realtime_pipboy::Raised();
        }

        void OnMapPress(const RE::ButtonEvent& e) {
            const int key = KeyOf(e);
            const bool hold = HoldsGlance();
            if (e.value == 0.0F) {
                const auto press = std::exchange(mapPress, {});
                if (press.opened) {
                    if (hold && press.raisedGlance && realtime_pipboy::Raised()) realtime_pipboy::HandleMapKey();
                } else if (key == kStart) {
                    // The pause menu vanilla would have opened on the press.
                    if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage("PauseMenu", RE::UI_MESSAGE_TYPE::kShow);
                } else {
                    // On the release, so nothing of this press is left to reach the open map or the game.
                    OpenMap(e);
                }
                return;
            }
            if (mapPress.opened) return;
            // The glance takes no input, so in hold mode it can come up on the press itself.
            if (key == kStart ? e.QHeldDownSecs() >= kStartHoldSecs : e.device == RE::INPUT_DEVICE::kKeyboard || hold) OpenOnce(e);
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
            spdlog::info("MapHotkey registered");
            fusionui::keys::Register("FusionMap", "Fusion Map", [] {
                const auto [key, modifiers] = fusionui::keys::CurrentHotkey("FusionMap", "OpenMapKey");
                return std::vector<fusionui::keys::Binding>{
                    {"closeMap", "Close full-screen map", "", fusionui::keys::FromKeyCode(key), modifiers, false, {"Full-screen map"}, "press"},
                    {"closeMapPad", "Close full-screen map", "", 277, 0, false, {"Full-screen map"}, "press"}
                };
            });
            fusionui::keys::RegisterHandledHotkey("FusionMap", "Fusion Map", {"OpenMapKey", i18n::Text("Open map"), kM},
                [](fusionui::keys::Binding& binding) {
                    binding.trigger = HoldsGlance() ? "hold" : "press";
                    binding.contexts = {"Gameplay"};
                    binding.conditions = i18n::Text("Full screen, Pip-Boy (realtime) or the standard Pip-Boy, per Map Options -> M opens. Eligible map pack; no text entry or blocking menus.");
                });
            fusionui::keys::RegisterHandledHotkey("FusionMap", "Fusion Map", {"OpenMap", i18n::Text("Open map (controller)"), kStart},
                [](fusionui::keys::Binding& binding) {
                    const bool start = binding.key == kStart;
                    binding.trigger = start ? "hold 1s" : "tap";
                    binding.conditions = start ?
                        i18n::Text("Full screen or Pip-Boy (realtime), per Map Options -> M opens (full screen when M opens the standard Pip-Boy). Short Start opens Pause on release.") :
                        i18n::Text("Opens the map instead of its normal action, wherever the map can open.");
                });
            fusionui::keys::RegisterHotkey("FusionMap", "Fusion Map", {"Minimap", i18n::Text("Show or hide minimap")},
                [] { MapBridge::Get().ToggleMinimap(); });
        }
    }

    bool MapHotkey::ShouldHandleEvent(const RE::InputEvent* e) {
        if (!e || e->eventType != RE::INPUT_EVENT_TYPE::kButton) {
            return false;
        }
        auto* button = e->As<RE::ButtonEvent>();
        if (!button) return false;
        if (TakesMapPress(*button)) return true;
        return realtime_pipboy::Raised() && realtime_pipboy::OnUserEvent(button->QUserEvent().c_str()) != realtime_pipboy::ButtonUse::Pass;
    }

    void MapHotkey::OnButtonEvent(const RE::ButtonEvent* e) {
        if (!e) return;
        if (mapPress.key && KeyOf(*e) == mapPress.key) {
            const_cast<RE::ButtonEvent*>(e)->disabled = true;
            OnMapPress(*e);
            return;
        }
        if (realtime_pipboy::OnButton(*e)) const_cast<RE::ButtonEvent*>(e)->disabled = true;
    }
}
