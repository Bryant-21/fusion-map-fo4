#pragma once

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace fo76mm::view::quests {
    inline constexpr std::array<std::string_view, 4> Tabs{"all", "main", "side", "misc"};
    inline constexpr std::array<std::string_view, 4> Sorts{"tracked", "nearest", "name", "recent"};

    // FO4's quest types: 1 is the main quest and 6 is what the Pip-Boy files under Miscellaneous; factions, DLC, side
    // and untyped quests are entries of their own there. `tales` is B21_GetQuestCategoryV1's: main, side, misc, leads, events.
    constexpr std::string_view Category(int questType, std::optional<std::uint32_t> tales = {}) {
        if (tales) return *tales == 0 ? "main" : *tales == 1 ? "side" : "misc";
        return questType == 1 ? "main" : questType == 6 ? "misc" : "side";
    }

    // The Pip-Boy shows a Miscellaneous quest by its objectives; its own name is often an untranslated working title.
    constexpr bool ShowsName(int questType, bool claimed) { return claimed || questType != 6; }

    inline bool InTab(std::string_view tab, std::string_view category) { return tab == "all" || tab == category; }

    inline std::string_view NextSort(std::string_view sort) {
        const auto at = std::ranges::find(Sorts, sort);
        return at == Sorts.end() || at + 1 == Sorts.end() ? Sorts.front() : *(at + 1);
    }

    struct Row {
        std::string_view name;
        bool tracked = false;
        double distance = 0;
        int recent = -1;   // the place of the quest's newest objective in the player's list; -1: none
    };

    inline bool NameBefore(std::string_view a, std::string_view b) {
        return std::ranges::lexicographical_compare(a, b, {}, [](unsigned char c) { return std::tolower(c); },
                                                    [](unsigned char c) { return std::tolower(c); });
    }

    inline bool Before(const Row& a, const Row& b, std::string_view sort) {
        if (sort == "nearest" && a.distance != b.distance) return a.distance < b.distance;
        if (sort == "recent" && a.recent != b.recent) return a.recent > b.recent;
        if (sort != "name" && a.tracked != b.tracked) return a.tracked;
        return NameBefore(a.name, b.name);
    }
}
