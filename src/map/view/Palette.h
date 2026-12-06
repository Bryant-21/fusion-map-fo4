#pragma once

#include "map/view/Markers.h"
#include "fusionui/Colorblind.h"

#include <cstdint>
#include <array>
#include <optional>
#include <string_view>

namespace fo76mm::view {
    struct Rgb {
        int r, g, b;
    };

    // Tint per icon luma band (see fusionui/tools/build_map_icons.py).
    struct Palette {
        Rgb bright, mid, dim, shadow;
    };

    inline constexpr Palette QuestPalette{{245, 203, 91}, {214, 154, 52}, {116, 76, 18}, {28, 16, 3}};
    inline constexpr Palette MutedPalette{{192, 200, 192}, {146, 154, 146}, {98, 106, 98}, {32, 38, 32}};
    inline constexpr Rgb Fo76LocationBlue{160, 200, 240};

    struct ColorblindPalette {
        const char* id;
        const char* label;
        Rgb location, quest, friendly, hostile;
    };

    inline constexpr auto ColorblindPalettes = [] {
        constexpr auto rgb = [](ImU32 c) {
            return Rgb{static_cast<int>(c >> IM_COL32_R_SHIFT & 0xFF), static_cast<int>(c >> IM_COL32_G_SHIFT & 0xFF),
                       static_cast<int>(c >> IM_COL32_B_SHIFT & 0xFF)};
        };
        std::array<ColorblindPalette, fusionui::colorblind::kPalettes.size()> palettes{};
        for (std::size_t i = 0; i < palettes.size(); ++i) {
            const auto& shared = fusionui::colorblind::kPalettes[i];
            palettes[i] = {shared.id.data(), shared.label.data(), rgb(shared.location), rgb(shared.quest), rgb(shared.friendly), rgb(shared.hostile)};
        }
        return palettes;
    }();

    const ColorblindPalette* FindColorblindPalette(std::string_view id);
    Palette QuestPaletteFor(std::string_view colorblindPalette);
    Rgb AttackColor(std::string_view colorblindPalette);

    struct PaletteContext {
        Palette pip;
        std::optional<Palette> world;
        bool colorize = false;
        bool alternateColors = false;
        std::string_view colorblindPalette = "off";
    };

    std::optional<Rgb> ParseColor(std::string_view value);
    std::uint32_t ResolveColor(std::string_view color, std::uint32_t hud, std::uint32_t pipboy);
    Palette PaletteFromColor(Rgb color);
    std::uint32_t MarkerTypeHash(std::string_view lowercaseSym);
    Rgb HsvToRgb(double h, double s, double v);
    Rgb MarkerTypeColor(std::string_view sym);

    const Palette& HostilePalette();

    Palette MarkerPalette(const Marker& m, const VisibilityContext& vis, const PaletteContext& ctx);
    float MarkerAlpha(const Marker& m, const VisibilityContext& vis);
}
