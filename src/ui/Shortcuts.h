#pragma once
// The full-screen map's action keys, rebindable on the Keybindings page (provider FusionMap) and read in the map's Draw.
// Plain navigation (Esc, Enter, Tab, arrows, D-pad, A) stays fixed.
#include "fusionui/Abi.h"
#include "fusionui/Common.h"
#include "fusionui/Keybindings.h"
#include "ui/UiText.h"

namespace fo76mm::ui::shortcuts {
    struct Shortcut {
        const char* id;
        const char* label;  // English; translated through translations/FusionMap.labels.txt
        int key;            // default, in fusionui::keys::Hotkey codes
        bool pipboy;        // also on the Pip-Boy's MAP tab, which then takes the key from the Pip-Boy
    };

    inline constexpr Shortcut kAll[]{
        {"MapCenter", "Center on player", 0x20, true},  // Space
        {"MapCenterPad", "Center on player (controller)", 279, true},  // Y
        {"MapPrevious", "Previous map", 0xBC, true},  // ,
        {"MapNext", "Next map", 0xBE, true},  // .
        {"MapPreviousPad", "Previous map or lower floor (controller)", 280, false},  // LT
        {"MapNextPad", "Next map or upper floor (controller)", 281, false},  // RT
        {"MapFloorDown", "Lower floor", 0x22, false},  // PgDn
        {"MapFloorUp", "Upper floor", 0x21, false},  // PgUp
        {"MapAllFloors", "All floors", 0x24, false},  // Home
        {"MapActivities", "World activity", 'E', true},
        {"MapActivitiesPad", "World activity (controller)", 278, false},  // X
        {"MapOptions", "Map Options", 'O', true},
        {"MapOptionsPad", "Map Options (controller)", 270, true},  // Start
        {"MapLocations", "Locations", 'L', false},
        {"MapRegions", "Regions", 'R', false},
        {"MapPhotoMode", "Photo Mode", 'T', false},
        {"MapZoomIn", "Zoom in", 0xBB, true},  // =
        {"MapZoomInKeypad", "Zoom in (keypad)", 0x6B, true},
        {"MapZoomOut", "Zoom out", 0xBD, true},  // -
        {"MapZoomOutKeypad", "Zoom out (keypad)", 0x6D, true},
        {"MapZoomInPad", "Zoom in (controller)", 275, false},  // RB
        {"MapZoomOutPad", "Zoom out (controller)", 274, false},  // LB
        {"MapBackPad", "Back / close map (controller)", 277, false},  // B
    };

    inline void Register() {
        for (const auto& s : kAll)
            fusionui::keys::RegisterHandledHotkey("FusionMap", "Fusion Map", {s.id, i18n::Text(s.label), s.key},
                [](fusionui::keys::Binding& binding) {
                    binding.contexts = {"Full-screen map"};
                    binding.trigger = "press";
                });
    }

    inline bool Pressed(const char* id, bool repeat = false) { return fusionui::keys::HotkeyPressed("FusionMap", id, repeat); }

    // The FUSIONUI_PAD_* glyph of a pad shortcut's current button, or kNoPad.
    inline std::uint32_t Pad(const char* id) {
        static constexpr std::uint32_t kGlyphs[]{FUSIONUI_PAD_DPAD_UP, FUSIONUI_PAD_DPAD_DOWN, FUSIONUI_PAD_DPAD_LEFT, FUSIONUI_PAD_DPAD_RIGHT,
            FUSIONUI_PAD_START, FUSIONUI_PAD_BACK, FUSIONUI_PAD_LS, FUSIONUI_PAD_RS, FUSIONUI_PAD_LB, FUSIONUI_PAD_RB, FUSIONUI_PAD_A,
            FUSIONUI_PAD_B, FUSIONUI_PAD_X, FUSIONUI_PAD_Y, FUSIONUI_PAD_LT, FUSIONUI_PAD_RT};  // from Hotkey code 266
        const int key = fusionui::keys::CurrentHotkey("FusionMap", id).first;
        return key >= 266 && key < 266 + static_cast<int>(std::size(kGlyphs)) ? kGlyphs[key - 266] : fusionui::common::kNoPad;
    }
    // The same for a button that shows only the glyph.
    inline std::uint32_t PadGlyph(const char* id) {
        const auto pad = Pad(id);
        return pad == fusionui::common::kNoPad ? pad : pad | fusionui::common::kPadGlyphOnly;
    }
    // A keyboard shortcut's current key as its button shows it ("O"); empty when unbound.
    inline std::string KeyText(const char* id) {
        const auto [key, modifiers] = fusionui::keys::CurrentHotkey("FusionMap", id);
        return key ? fusionui::keys::ChordName({.key = fusionui::keys::FromKeyCode(key), .modifiers = modifiers}) : std::string{};
    }

    // Whether the Pip-Boy's MAP tab takes this key (a keyboard virtual key, or a Hotkey gamepad code) for the map, with
    // `held` the controller button held first (keys::HeldPadButton; 0 for none, -1 for a release, which always matches).
    inline bool PipboyTakes(int key, int held) {
        for (const auto& s : kAll) {
            const auto [bound, modifiers] = fusionui::keys::CurrentHotkey("FusionMap", s.id);
            const int first = fusionui::keys::HeldPadButton(modifiers);
            if (s.pipboy && key && bound == key && (!first || held < 0 || first == held)) return true;
        }
        return false;
    }
}
