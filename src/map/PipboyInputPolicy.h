#pragma once

#include <cstdint>

// Which game buttons the map on the Pip-Boy's MAP tab takes. The map gets the buttons its own UI uses; the
// Pip-Boy keeps its pages (LT / RT, W / S), local map (X, R), Tab, LB / RB and B / Esc with no panel open.
namespace fo76mm::pipboy_input {
    enum class Device { Keyboard, Mouse, Gamepad, Other };

    struct MapWants {
        bool typing = false;      // a text field takes every key
        bool back = false;        // B / Esc close a panel
        bool navigating = false;  // D-pad / arrows walk a panel
        bool binding = false;     // a key button takes the next press, whatever it is
    };

    struct Route {
        bool forward = false;  // the map sees it
        bool consume = false;  // the Pip-Boy does not
    };

    // `code`: FO4 ButtonEvent idCode (Win32 virtual key, mouse button, XInput button bit). `shortcut`: the player bound
    // it to one of the map's keys that work here (ui/Shortcuts.h).
    inline Route RouteButton(Device device, std::uint32_t code, bool pressed, bool cursorOnMap, MapWants wants, bool shortcut = false) {
        if (wants.binding && pressed && device != Device::Mouse) return {.forward = true, .consume = true};
        Route route;
        if (shortcut && device != Device::Mouse) route.forward = route.consume = true;
        else switch (device) {
        case Device::Keyboard:
            switch (code) {
            case 0x1B: route.forward = route.consume = wants.back || wants.typing; break;            // Esc
            case 0x25: case 0x27: route.forward = route.consume = wants.navigating || wants.typing; break;  // ← →
            case 0x0D: case 0x20: case 0x26: case 0x28:  // Enter, Space, ↑ ↓
                route.forward = route.consume = true;
                break;
            default: route.forward = route.consume = wants.typing; break;
            }
            break;
        case Device::Mouse:
            // Clicks off the map still reach the Pip-Boy's tabs; the stock map holder ignores the rest.
            route.forward = cursorOnMap;
            break;
        case Device::Gamepad:
            switch (code) {
            case 0x1000: route.forward = route.consume = cursorOnMap; break;  // A clicks at the Pip-Boy's cursor
            case 0x2000: route.forward = route.consume = wants.back; break;   // B
            case 0x0001: case 0x0002:  // D-pad ↑ ↓
                route.forward = route.consume = true;
                break;
            case 0x0004: case 0x0008: route.forward = route.consume = wants.navigating; break;  // D-pad ← →
            default: break;
            }
            break;
        case Device::Other:
            break;
        }
        // A release always reaches the map, so nothing it saw pressed stays held.
        if (!pressed) route.forward = true;
        return route;
    }
}
