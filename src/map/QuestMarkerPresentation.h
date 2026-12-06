#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace fo76mm::quest_marker {
    enum class Shape { None, Square, Diamond };

    constexpr Shape SelectShape(std::string_view symbol, bool = false) noexcept {
        if (symbol == "b21_MainQuest") return Shape::Square;
        return Shape::None;
    }

    enum class Icon {
        kQuest,
        kDoor,
        kMultiple,
    };

    constexpr Icon SelectIcon(std::optional<std::int32_t> markerType,
                              bool onDoor,
                              bool shared) noexcept {
        if (onDoor || markerType == 0x02 || markerType == 0x54) return Icon::kDoor;
        if (shared || markerType == 0x55) return Icon::kMultiple;
        return Icon::kQuest;
    }

    constexpr std::string_view Symbol(Icon icon) noexcept {
        switch (icon) {
        case Icon::kDoor: return "fo4_QuestDoor";
        case Icon::kMultiple: return "fo4_QuestMultiple";
        default: return "fo4_Quest";
        }
    }
}
