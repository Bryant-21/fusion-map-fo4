#pragma once

#include "fusionui/Kit.h"
#include "core/FrameBacking.h"
#include "styles/HudDraw.h"
#include "ui/StyleRules.h"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>

namespace fo76mm::ui::theme {
    using namespace fusionui::kit::theme;
    using Family = style::Family;

    // The Fusion style MapClient::ApplyStyle set for this frame.
    inline Family Look() { return style::Look(fusionui::modern::theme::CurrentAppearance().family); }
    inline bool Fo76() { return Look() == Family::Fallout76; }
    inline std::string Caption(std::string_view text) { return style::Caption(Look(), text); }

    // The fo76 style keeps FusionHUD's fo76 colour scheme (MapClient::Draw sets it): body text, keys and actions take
    // its cream, titles and selections its gold, which MapClient also makes kit::Accent(). Every other style inks in
    // the HUD colour, as FusionHUD's styles do.
    inline ImU32 Ink() { return Fo76() ? fusionui::fo76::theme::Hud(fusionui::fo76::theme::Ink) : fusionui::common::HudColor(); }
    inline ImU32 Gold() { return Fo76() ? fusionui::fo76::theme::Hud(fusionui::fo76::theme::Gold) : fusionui::common::HudColor(); }
    inline ImU32 GoldLight() { return Fo76() ? fusionui::fo76::theme::Hud(fusionui::fo76::theme::GoldLight) : Gold(); }
    inline ImU32 Secondary() {
        const ImU32 c = Ink();
        const auto dim = [&](int shift) { return static_cast<ImU32>(static_cast<float>((c >> shift) & 0xFF) * 0.85F) << shift; };
        return dim(IM_COL32_R_SHIFT) | dim(IM_COL32_G_SHIFT) | dim(IM_COL32_B_SHIFT) | (c & IM_COL32_A_MASK);
    }
    inline ImU32 Edge() { return fusionui::kit::Accent(1.0F, 102); }
    // Text on a selection (Plate): dark on the fo4 and fo76 styles' solid fills, the ink on the other styles' outlined ones.
    inline ImU32 OnPlate() {
        const auto look = Look();
        return style::SolidHighlight(look) ? fusionui::uicolors::OnHighlight(look == Family::Fallout76 ? DarkOnGold : IM_COL32_BLACK) : Ink();
    }

    // fusionui::styles::frames::Panel's glass, in screen pixels.
    inline ImU32 PanelFill() {
        namespace modern = fusionui::modern::theme;
        switch (Look()) {
        case Family::Fallout76: return modern::SchemeFill(Panel);
        case Family::Fallout4: return modern::Backdrop(fusionui::core::framebacking::Fo4Shade(fusionui::common::HudColor()));
        case Family::Skyrim: return modern::Backdrop(IM_COL32(0, 0, 0, 190));
        case Family::Starfield: return modern::Backdrop(IM_COL32(16, 27, 39, 225));
        default: return modern::Backdrop(IM_COL32(13, 13, 13, 170));
        }
    }
    // A fill of the map's own, under the Custom scheme's background; `hot` sets a hovered one apart from the rest.
    // `fill` is the fo76 style's colour; the other styles take their PanelFill, its alpha scaled by `fill`'s.
    inline ImU32 Fill(ImU32 fill, bool hot = false) {
        const bool fo76 = Fo76();
        ImU32 picked = fusionui::modern::theme::SchemeFill(fill);
        if (!fo76) {
            const ImU32 panel = PanelFill();
            const ImU32 alpha = ((panel >> IM_COL32_A_SHIFT & 0xFF) * (fill >> IM_COL32_A_SHIFT & 0xFF) + 127) / 255;
            picked = (panel & ~IM_COL32_A_MASK) | alpha << IM_COL32_A_SHIFT;
        }
        if ((fo76 && picked == fill) || !hot) return picked;
        const auto lift = [&](int shift) { return static_cast<ImU32>(static_cast<float>(picked >> shift & 0xFF) * 0.85F + 255 * 0.15F) << shift; };
        return lift(IM_COL32_R_SHIFT) | lift(IM_COL32_G_SHIFT) | lift(IM_COL32_B_SHIFT) | (picked & IM_COL32_A_MASK);
    }
    // Quiet text (off toggles, finished objectives): `fo76` in the fo76 style, the ink at half strength elsewhere.
    inline ImU32 Muted(ImU32 fo76) {
        if (Fo76()) return fo76;
        const ImU32 ink = Ink();
        return (ink & ~IM_COL32_A_MASK) | ((ink >> IM_COL32_A_SHIFT & 0xFF) * 55 / 100) << IM_COL32_A_SHIFT;
    }
    inline ImU32 WarningInk(ImU32 ink) { return fusionui::uicolors::Color(fusionui::uicolors::Role::Warning, ink); }
    // A framed window's background: FO3 / FNV leave it clear and Frame() lays the soft backing inside the brackets.
    inline ImU32 WindowFill() { return Look() == Family::NewVegas ? IM_COL32(0, 0, 0, 0) : PanelFill(); }

    inline void Diamond(ImDrawList* list, ImVec2 c, float r, ImU32 ink) {
        list->AddQuad({c.x, c.y - r}, {c.x + r, c.y}, {c.x, c.y + r}, {c.x - r, c.y}, ink, std::max(1.0F, r / 4));
    }

    // Draw on the window's own draw list right after Begin: fusionui::styles::frames::Panel's rules and numbers in
    // screen pixels (`unit` = one 720-stage unit).
    inline void Frame(ImDrawList* list, ImVec2 min, ImVec2 max) {
        const auto look = Look();
        const float unit = fusionui::kit::UiScale() * 1.5F;
        const ImU32 ink = Gold();
        const auto faded = [&](float alpha) { return (ink & ~IM_COL32_A_MASK) | static_cast<ImU32>(alpha * 255) << IM_COL32_A_SHIFT; };
        list->PushClipRectFullScreen();
        if (look == Family::Fallout76) {
            list->AddRect(min, max, fusionui::fo76::theme::WindowBorder, 0, 0, unit * fusionui::fo76::theme::kWindowBorderWidth / 1.5F);
        } else if (look == Family::Starfield) {
            list->AddRect(min, max, faded(0.65F), 0, 0, unit);
            list->AddRectFilled(min, {min.x + 3 * unit, max.y}, ink);
        } else if (look == Family::Skyrim) {
            for (const float inset : {0.0F, 3 * unit}) {
                list->AddLine({min.x + 8 * unit, min.y + inset}, {max.x - 8 * unit, min.y + inset}, faded(0.6F), unit);
                list->AddLine({min.x + 8 * unit, max.y - inset}, {max.x - 8 * unit, max.y - inset}, faded(0.6F), unit);
            }
            Diamond(list, {min.x, (min.y + max.y) / 2}, 4 * unit, ink);
            Diamond(list, {max.x, (min.y + max.y) / 2}, 4 * unit, ink);
        } else {
            const bool classic = look == Family::NewVegas;
            if (classic) fusionui::core::framebacking::ClassicBacking(list, min, max, PanelFill(), unit);
            const float cap = (classic ? 8 : 6) * unit, width = 2 * unit;
            for (const float side : {min.x, max.x}) {
                const float inner = side == min.x ? side + cap : side - cap;
                list->AddLine({side, min.y}, {side, max.y}, ink, width);
                list->AddLine({side, min.y}, {inner, min.y}, ink, classic ? unit : width);
                list->AddLine({side, max.y}, {inner, max.y}, ink, classic ? unit : width);
            }
        }
        list->PopClipRect();
    }
    inline void Frame() {
        const ImVec2 at = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        Frame(ImGui::GetWindowDrawList(), at, {at.x + size.x, at.y + size.y});
    }

    // The style's menu text shadow, in screen pixels (`unit` = one stage unit of the style: 1080 for fo76, else 720): fo4
    // none, fo76 fo76::kTextShadow, the others the kit's soft menu shadow. `draw(offset, tint)` runs once per tap; draw the
    // text itself after. `alpha` is the ink's alpha, 0..1.
    template <class Draw>
    void TextShadow(float displayHeight, float alpha, Draw&& draw) {
        const auto look = Look();
        if (look == Family::Fallout4) return;
        const bool fo76 = look == Family::Fallout76;
        const float unit = displayHeight / (fo76 ? 1080.0F : 720.0F);
        // ShadowLayers scales its distances by fo4::Px: undo that, so the offsets land in screen pixels of `unit`.
        const float k = unit / fusionui::fo4::Px(1);
        fusionui::fo76::ShadowLayers(fo76 ? fusionui::fo76::kTextShadow : fusionui::styles::hudDraw::kMenuShadow, alpha,
                                     [&](ImVec2 offset, ImU32 tint) { draw(ImVec2{offset.x * k, offset.y * k}, tint); });
    }

    // The fo76 style's selection plate (fo76::RadialRect) in screen pixels: GoldLight at the centre, Gold on the inscribed
    // ellipse. fo76::SelectionPlate draws on the fo4 stage canvas, which the map's screen-space windows don't use.
    inline void Fo76Plate(ImDrawList* list, ImVec2 min, ImVec2 max) {
        const ImU32 inner = GoldLight(), outer = Gold();
        const ImVec2 c{(min.x + max.x) / 2, (min.y + max.y) / 2};
        const float rx = std::max((max.x - min.x) / 2, 0.01F), ry = std::max((max.y - min.y) / 2, 0.01F);
        const ImVec2 corners[5]{min, {max.x, min.y}, max, {min.x, max.y}, min};
        constexpr int kPerEdge = 6, kRim = 4 * kPerEdge;
        list->PrimReserve(kRim * 3, kRim + 1);
        const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
        const auto base = static_cast<ImDrawIdx>(list->_VtxCurrentIdx);
        list->PrimWriteVtx(c, uv, inner);
        for (int e = 0; e < 4; ++e)
            for (int i = 0; i < kPerEdge; ++i) {
                const float t = static_cast<float>(i) / kPerEdge;
                const ImVec2 p{corners[e].x + (corners[e + 1].x - corners[e].x) * t, corners[e].y + (corners[e + 1].y - corners[e].y) * t};
                const float d = std::min(std::hypot((p.x - c.x) / rx, (p.y - c.y) / ry), 1.0F);
                const auto mix = [&](int shift) {
                    const float a = static_cast<float>((inner >> shift) & 0xFF), b = static_cast<float>((outer >> shift) & 0xFF);
                    return static_cast<ImU32>(a + (b - a) * d + 0.5F) << shift;
                };
                list->PrimWriteVtx(p, uv, mix(IM_COL32_R_SHIFT) | mix(IM_COL32_G_SHIFT) | mix(IM_COL32_B_SHIFT) | mix(IM_COL32_A_SHIFT));
            }
        for (int i = 0; i < kRim; ++i) {
            list->PrimWriteIdx(base);
            list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
            list->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % kRim));
        }
    }

    // FusionHUD's menuparts::Highlight in screen pixels.
    inline void Plate(ImDrawList* list, ImVec2 min, ImVec2 max) {
        const float px = fusionui::kit::UiScale();
        const ImU32 ink = fusionui::uicolors::Color(fusionui::uicolors::Role::Highlight, Gold());
        const auto faded = [&](float alpha) { return (ink & ~IM_COL32_A_MASK) | static_cast<ImU32>(alpha * 255) << IM_COL32_A_SHIFT; };
        switch (Look()) {
        case Family::Fallout76: Fo76Plate(list, min, max); break;
        case Family::Fallout4: list->AddRectFilled(min, max, ink); break;
        case Family::Skyrim: {
            // The diamonds sit inside the row: a window's clip would halve them on its edge.
            const float y = (min.y + max.y) / 2, r = std::min(5 * px, (max.y - min.y) / 2 - 1), inset = r + 2 * px;
            list->AddRectFilled(min, max, faded(0.12F));
            list->AddLine({min.x + inset, min.y}, {max.x - inset, min.y}, faded(0.6F), std::max(1.0F, px));
            list->AddLine({min.x + inset, max.y}, {max.x - inset, max.y}, faded(0.6F), std::max(1.0F, px));
            Diamond(list, {min.x + inset, y}, r, ink);
            Diamond(list, {max.x - inset, y}, r, ink);
            break;
        }
        case Family::Starfield:
            list->AddRectFilled(min, max, faded(0.18F));
            list->AddRectFilled(min, {min.x + 3 * px, max.y}, ink);
            break;
        default:
            list->AddRectFilled(min, max, faded(40.0F / 255));
            list->AddRect(min, max, ink, 0, 0, std::max(1.0F, px));
            break;
        }
    }

    // A hovered list row: the fo76 style's grey row, the style's selection elsewhere. RowInk is the row's text on it.
    inline void RowHover(ImDrawList* list, ImVec2 min, ImVec2 max) {
        if (Fo76()) list->AddRectFilled(min, max, Fill(IM_COL32(0x56, 0x61, 0x67, 0xFF), true));
        else Plate(list, min, max);
    }
    inline ImU32 RowInk(bool hot, ImU32 ink) { return hot && !Fo76() ? OnPlate() : ink; }

    // kit::Button in the style: fo76 and fo4 keep its solid accent fill, the rest draw their Plate. The label shows
    // in the style's caption case.
    inline bool Button(const char* label, ImVec2 size = {0, 0}, bool enabled = true, std::uint32_t padButton = fusionui::common::kNoPad) {
        const std::string caption = Caption(label);
        if (style::SolidHighlight(Look())) return fusionui::kit::Button(caption.c_str(), size, enabled, padButton);
        using namespace fusionui::common;
        const bool pressable = padButton == kNoPad || !(padButton & kPadGlyphOnly);
        if (padButton != kNoPad) padButton &= ~kPadGlyphOnly;
        const auto text = ImGui::CalcTextSize(caption.c_str(), nullptr, true);
        const auto& imstyle = ImGui::GetStyle();
        const bool glyph = padButton != kNoPad && ActiveDevice() == FUSIONUI_DEVICE_GAMEPAD;
        const float r = text.y * 0.55F;
        const float glyphWidth = glyph ? PadGlyphWidth(r, padButton) + imstyle.ItemInnerSpacing.x : 0.0F;
        if (size.x <= 0) size.x = text.x + glyphWidth + imstyle.FramePadding.x * 2;
        if (size.y <= 0) size.y = text.y + imstyle.FramePadding.y * 2;
        if (!enabled) ImGui::BeginDisabled();
        const auto pos = ImGui::GetCursorScreenPos();
        bool pressed = ImGui::InvisibleButton(caption.c_str(), size, ImGuiButtonFlags_EnableNav);
        const bool hot = enabled && (ImGui::IsItemHovered() || ItemNavFocused() || ImGui::IsItemActive());
        auto* list = ImGui::GetWindowDrawList();
        if (hot) Plate(list, pos, {pos.x + size.x, pos.y + size.y});
        const ImU32 color = !enabled ? Disabled : hot ? OnPlate() : ImGui::GetColorU32(ImGuiCol_Text);
        const float left = pos.x + imstyle.FramePadding.x + (size.x - imstyle.FramePadding.x * 2 - text.x - glyphWidth) * imstyle.ButtonTextAlign.x;
        if (glyph) PadGlyph(list, {left + glyphWidth * 0.5F - imstyle.ItemInnerSpacing.x * 0.5F, pos.y + size.y * 0.5F}, r, padButton);
        list->AddText({left + glyphWidth, pos.y + (size.y - text.y) * 0.5F}, color, caption.c_str(), ImGui::FindRenderedTextEnd(caption.c_str()));
        if (!enabled) ImGui::EndDisabled();
        if (glyph && enabled && pressable && PadPressed(padButton)) pressed = true;
        return pressed && enabled;
    }

    // Text() sizes already carry style::FontScale.
    inline fusionui::common::Fonts Fonts() {
        auto fonts = fusionui::common::CurrentFonts();
        if (style::SolidHighlight(Look())) return fonts;
        const auto& own = fusionui::modern::theme::CurrentFonts();
        if (own.body) fonts.regular = own.body;
        if (own.bold) fonts.bold = own.bold;
        return fonts;
    }
}
