#include "map/view/Palette.h"
#include "map/view/MarkerColors.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <regex>
#include <string>

namespace fo76mm::view {
    namespace {
        // Halves round toward +infinity, unlike std::round.
        int JsRound(double v) { return static_cast<int>(std::floor(v + 0.5)); }

        Rgb Scale(Rgb c, double k) { return {JsRound(c.r * k), JsRound(c.g * k), JsRound(c.b * k)}; }

        std::string Lower(std::string_view s) {
            std::string out(s);
            std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        }
    }

    std::optional<Rgb> ParseColor(std::string_view value) {
        static const std::regex hex(R"(^#([0-9a-f]{3}|[0-9a-f]{6})$)", std::regex::icase);
        static const std::regex rgb(R"(^rgb\(\s*(\d+),\s*(\d+),\s*(\d+)\s*\)$)", std::regex::icase);
        const auto first = value.find_first_not_of(" \t\r\n");
        if (first == std::string_view::npos) return std::nullopt;
        const std::string s(value.substr(first, value.find_last_not_of(" \t\r\n") - first + 1));
        std::smatch m;
        if (std::regex_match(s, m, hex)) {
            std::string h = m[1].str();
            if (h.size() == 3) h = {h[0], h[0], h[1], h[1], h[2], h[2]};
            const auto n = std::stoul(h, nullptr, 16);
            return Rgb{static_cast<int>((n >> 16) & 255), static_cast<int>((n >> 8) & 255), static_cast<int>(n & 255)};
        }
        if (std::regex_match(s, m, rgb)) return Rgb{std::stoi(m[1].str()), std::stoi(m[2].str()), std::stoi(m[3].str())};
        return std::nullopt;
    }

    std::uint32_t ResolveColor(std::string_view color, std::uint32_t hud, std::uint32_t pipboy) {
        if (color == "hud") return hud;
        if (const auto rgb = ParseColor(color))
            return 0xFF000000u | static_cast<std::uint32_t>(rgb->r) |
                   static_cast<std::uint32_t>(rgb->g) << 8 | static_cast<std::uint32_t>(rgb->b) << 16;
        return pipboy;
    }

    Palette PaletteFromColor(Rgb c) {
        c = {std::clamp(c.r, 0, 255), std::clamp(c.g, 0, 255), std::clamp(c.b, 0, 255)};
        return {c, Scale(c, 0.76), Scale(c, 0.44), Scale(c, 0.10)};
    }

    std::uint32_t MarkerTypeHash(std::string_view lowercaseSym) {
        std::uint32_t hash = 2166136261u;
        for (const char c : lowercaseSym.empty() ? std::string_view("unknown") : lowercaseSym) {
            hash ^= static_cast<unsigned char>(c);
            hash *= 16777619u;
        }
        return hash;
    }

    Rgb HsvToRgb(double h, double s, double v) {
        const double c = v * s;
        const double x = c * (1 - std::fabs(std::fmod(h / 60, 2) - 1));
        const double m = v - c;
        double r = 0, g = 0, b = 0;
        if (h < 60) {
            r = c;
            g = x;
        } else if (h < 120) {
            r = x;
            g = c;
        } else if (h < 180) {
            g = c;
            b = x;
        } else if (h < 240) {
            g = x;
            b = c;
        } else if (h < 300) {
            r = x;
            b = c;
        } else {
            r = c;
            b = x;
        }
        return {JsRound((r + m) * 255), JsRound((g + m) * 255), JsRound((b + m) * 255)};
    }

    Rgb MarkerTypeColor(std::string_view sym) {
        static const std::regex hostile(
            "raider|disciples|operators|hostile|enemy|gunner|mutant|scorch|cultist|blood|mothman|fiend|(^|_)pack($|_)");
        static const std::regex faction(
            "settlement|sanctuary|minutemen|bunkerhill|castle|railroad|brotherhood|prydwen|responders|foundation|vassal|"
            "workshop|goodneighbor|diamondcity|(^|_)bos($|_)");
        static const std::regex radiation("radioactive|nuke|radiation");
        static const std::regex vault("vault");
        static const std::regex water("pond|lake|river|water|submarine|shipwreck|pier");
        static const std::regex military("military|police|airfield|bunker|sentinel");

        const std::string name = Lower(sym.empty() ? std::string_view("unknown") : sym);
        const std::uint32_t hash = MarkerTypeHash(name);
        std::uint32_t hue = hash % 360;
        if (std::regex_search(name, hostile)) hue = 4 + hash % 29;
        else if (std::regex_search(name, faction)) hue = 198 + hash % 31;
        else if (std::regex_search(name, radiation)) hue = 82 + hash % 24;
        else if (std::regex_search(name, vault)) hue = 266 + hash % 30;
        else if (std::regex_search(name, water)) hue = 174 + hash % 24;
        else if (std::regex_search(name, military)) hue = 37 + hash % 24;
        const double saturation = 0.68 + ((hash >> 9) % 20) / 100.0;
        const double value = 0.88 + ((hash >> 18) % 12) / 100.0;
        const auto c = HsvToRgb(hue, saturation, value);
        return {std::clamp(c.r, 0, 255), std::clamp(c.g, 0, 255), std::clamp(c.b, 0, 255)};
    }

    const Palette& HostilePalette() {
        static const Palette palette = PaletteFromColor(*ParseColor("#f57159"));
        return palette;
    }

    const ColorblindPalette* FindColorblindPalette(std::string_view id) {
        for (const auto& palette : ColorblindPalettes)
            if (id == palette.id) return &palette;
        return nullptr;
    }

    namespace {
        // 0: not chosen; else 0x01RRGGBB.
        std::atomic<std::uint32_t> iconColors[5];

        std::uint32_t Pack(const std::optional<Rgb>& color) {
            return color ? 0x1000000U | color->r << 16 | color->g << 8 | color->b : 0;
        }

        std::optional<Rgb> Unpack(std::uint32_t packed) {
            if (!packed) return std::nullopt;
            return Rgb{static_cast<std::uint8_t>(packed >> 16), static_cast<std::uint8_t>(packed >> 8), static_cast<std::uint8_t>(packed)};
        }
    }

    void SetIconColors(const IconColors& colors) {
        const std::optional<Rgb>* all[]{&colors.enemy, &colors.friendly, &colors.companion, &colors.quest, &colors.player};
        for (int i = 0; i < 5; ++i) iconColors[i] = Pack(*all[i]);
    }

    IconColors CurrentIconColors() {
        return {Unpack(iconColors[0]), Unpack(iconColors[1]), Unpack(iconColors[2]), Unpack(iconColors[3]), Unpack(iconColors[4])};
    }

    Palette QuestPaletteFor(std::string_view colorblindPalette, bool chosenColors) {
        if (const auto chosen = chosenColors ? Unpack(iconColors[3]) : std::nullopt) return PaletteFromColor(*chosen);
        const auto* palette = FindColorblindPalette(colorblindPalette);
        return palette ? PaletteFromColor(palette->quest) : QuestPalette;
    }

    Rgb AttackColor(std::string_view colorblindPalette) {
        if (const auto* palette = FindColorblindPalette(colorblindPalette)) return palette->hostile;
        return colorblindPalette == "alternate" ? Rgb{255, 180, 84} : Rgb{255, 64, 64};
    }

    Rgb DangerColor(enemy_level::Danger danger, std::string_view colorblindPalette) {
        const auto* preset = FindColorblindPalette(colorblindPalette);
        switch (danger) {
        case enemy_level::Danger::Low: return preset ? preset->friendly : Rgb{104, 204, 112};
        case enemy_level::Danger::High: return preset ? preset->hostile : HostilePalette().bright;
        default: return preset ? preset->quest : QuestPalette.bright;
        }
    }

    Palette MarkerPalette(const Marker& m, const VisibilityContext& vis, const PaletteContext& ctx) {
        if (m.kind == MarkerKind::Actor && m.dead) {
            const auto* palette = FindColorblindPalette(ctx.colorblindPalette);
            return palette ? PaletteFromColor(palette->quest) : ctx.pip;
        }
        if (m.kind == MarkerKind::Actor && ctx.iconColors) {
            if (const auto chosen = Unpack(iconColors[m.companion ? 2 : m.hostile ? 0 : 1])) return PaletteFromColor(*chosen);
        }
        if (const auto& picked = m.hostile ? ctx.enemy : ctx.friendly; picked && m.kind == MarkerKind::Actor) return *picked;
        if (const auto* palette = FindColorblindPalette(ctx.colorblindPalette)) {
            if (m.kind == MarkerKind::Pin) return PaletteFromColor(palette->quest);
            if (m.kind == MarkerKind::Actor) return PaletteFromColor(m.hostile ? palette->hostile : palette->friendly);
            if (m.kind == MarkerKind::Quest && !m.tracked) return MutedPalette;
            if (IsActivity(m)) return PaletteFromColor(palette->quest);
            return HasDiscoveredTravel(m, vis) ? PaletteFromColor(palette->location) : MutedPalette;
        }
        if (m.kind == MarkerKind::Pin) return QuestPalette;
        if (m.kind == MarkerKind::Actor && ctx.alternateColors) {
            auto palette = PaletteFromColor(m.hostile ? Rgb{0xff, 0xb4, 0x54} : Rgb{0x70, 0xca, 0xff});
            palette.shadow = {0x18, 0x1c, 0x1d};
            return palette;
        }
        if (m.kind == MarkerKind::Actor) return m.hostile ? HostilePalette() : ctx.pip;  // as the HUD compass colours actors
        if (m.kind == MarkerKind::Quest && !m.tracked) return MutedPalette;
        if (IsActivity(m)) return QuestPalette;
        if (!HasDiscoveredTravel(m, vis)) return MutedPalette;
        if (ctx.colorize) {
            const auto chosen = ctx.colors ? MarkerSetColor(*ctx.colors, m) : std::nullopt;
            return PaletteFromColor(chosen ? *chosen : MarkerTypeColor(m.sym));
        }
        return ctx.world ? *ctx.world : ctx.pip;
    }

    float FloorAlpha(const Marker& m, const VisibilityContext& vis) {
        return m.floor >= 0 && vis.floor >= 0 && m.floor != vis.floor ? 0.35F : 1.0F;
    }

    float MarkerAlpha(const Marker& m, const VisibilityContext& vis) { return (UsesFullPalette(m, vis) ? 1.0F : 0.82F) * FloorAlpha(m, vis); }
}
