#pragma once

#include "fusionui/modern/Theme.h"

#include <algorithm>
#include <string>
#include <string_view>

// Rules that need no ImGui context; Theme.h draws with them.
namespace fo76mm::ui::style {
    using Family = fusionui::modern::theme::Family;

    // Fallout 3 draws as New Vegas; the modern window theme (the hosted settings page) keeps the map's fo76 look.
    constexpr Family Look(Family family) {
        if (family == Family::Fallout3) return Family::NewVegas;
        return family == Family::Modern ? Family::Fallout76 : family;
    }

    // The fo4 and fo76 styles fill a selection solid, so the text on it turns dark (FusionHUD's menuparts::OnHighlight).
    constexpr bool SolidHighlight(Family family) { return family == Family::Fallout4 || family == Family::Fallout76; }

    // The map's text sizes were set for Roboto Condensed (the fo4 and fo76 styles); the other faces keep their size
    // relative to it as core::styles::FontEm sets them against the fo4 style's.
    constexpr float FontScale(Family family) {
        constexpr float fo4 = 2400.0F / 2048;
        switch (family) {
        case Family::Fallout3:
        // The monospace face runs wider than its em says: at FontEm's 0.96 the map's fixed-width panels overflowed.
        case Family::NewVegas: return 0.88F;
        case Family::Skyrim: return 1445.0F / 1000 / fo4;
        // Starfield's captions are capitals in a wide semibold face: at its em the panels' button rows overflowed.
        case Family::Starfield: return 0.9F;
        default: return 1.0F;
        }
    }

    // Caption case: Starfield sets captions in capitals, Skyrim never does (an all-capitals caption becomes title case,
    // keeping two-letter abbreviations such as WS); the rest keep the text. Only the shown part changes: an ImGui "##id"
    // suffix is kept as it is.
    inline std::string Caption(Family family, std::string_view text) {
        std::string out(text);
        const auto shown = std::min(out.find("##"), out.size());
        const auto ascii = [](char c, char from, char to) { return c >= from && c <= to; };
        if (family == Family::Starfield) {
            for (std::size_t i = 0; i < shown; ++i)
                if (ascii(out[i], 'a', 'z')) out[i] = static_cast<char>(out[i] - 'a' + 'A');
        } else if (family == Family::Skyrim) {
            for (std::size_t i = 0; i < shown; ++i)
                if (ascii(out[i], 'a', 'z')) return out;
            const auto letter = [&](std::size_t i) { return i < shown && (ascii(out[i], 'A', 'Z') || ascii(out[i], 'a', 'z')); };
            for (std::size_t start = 0; start < shown; ++start) {
                if (!letter(start) || (start > 0 && letter(start - 1))) continue;
                std::size_t end = start;
                while (letter(end)) ++end;
                if (end - start <= 2) continue;
                for (std::size_t i = start + 1; i < end; ++i) out[i] = static_cast<char>(out[i] - 'A' + 'a');
            }
        }
        return out;
    }

    // The bottom bar's row drawn at `fit` measured `used` against `room`: the next frame's fit fills the room, never past
    // full size. Its fixed-size parts (padding, square zoom buttons) make it settle over a few frames.
    // ImGui draws text at whole-pixel sizes, so a slightly larger fit can widen the row by a whole step. Growing leaves room
    // for that step of the row's smallest text: without it the bar flickers between a size too wide and one too narrow.
    inline float FooterFit(float fit, float room, float used, float smallestText) {
        if (used <= 0 || room <= 0) return 1.0F;
        float change = room / used;
        if (change > 1) change = std::max(1.0F, change / (1 + 1 / (smallestText * fit - 0.5F)));
        return std::clamp(fit * change, 0.5F, 1.0F);
    }
}
