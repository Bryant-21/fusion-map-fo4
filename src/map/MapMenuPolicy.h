#pragma once

#include <cstdint>
#include <span>
#include <string_view>

namespace fo76mm::map_menu {
    struct OpenMenu {
        std::string_view name;
        bool claimsInput;
    };

    inline bool HasBlockingMenu(std::uint32_t menuMode, std::span<const OpenMenu> menus) {
        if (menuMode != 0) return true;
        for (const auto& menu : menus) {
            if (menu.name == "HUDMenu" || menu.name == "ButtonBarMenu" || menu.name == "CursorMenu") continue;
            if (menu.claimsInput || menu.name == "Console" || menu.name == "LoadingMenu" ||
                menu.name == "MainMenu" || menu.name == "DialogueMenu" ||
                menu.name == "WorkshopMenu" || menu.name == "VATSMenu") return true;
        }
        return false;
    }
}
