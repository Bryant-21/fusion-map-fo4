#pragma once

#include <algorithm>
#include <initializer_list>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace fo76mm::realtime_pipboy {
    // The saved Map Options choice, else the TOML default ([Pipboy] MOpens); anything unknown is the full-screen map.
    inline std::string MOpens(const nlohmann::json& saved, std::string_view tomlDefault) {
        const auto valid = [](std::string_view mode) { return mode == "fullscreen" || mode == "pipboy" || mode == "standard"; };
        if (saved.is_object() && saved.contains("mOpens") && saved["mOpens"].is_string() && valid(saved["mOpens"].get<std::string>()))
            return saved["mOpens"];
        return valid(tomlDefault) ? std::string(tomlDefault) : "fullscreen";
    }

    // A key and the modifiers held with it; key 0 is unbound.
    struct Chord {
        int key = 0, modifiers = 0;
    };

    enum class MapKey { None, Open, Realtime };

    // What a press is bound to. A key bound without modifiers also works with them held, so the map opens while
    // sprinting, but an exact chord beats it. One chord bound to both is the realtime map, which only the player can bind.
    inline MapKey KeyFor(Chord pressed, std::initializer_list<Chord> open, std::initializer_list<Chord> realtime) {
        const auto match = [&](std::initializer_list<Chord> chords) {
            int best = 0;
            for (const auto& bound : chords)
                if (bound.key && bound.key == pressed.key && (!bound.modifiers || bound.modifiers == pressed.modifiers))
                    best = std::max(best, bound.modifiers ? 2 : 1);
            return best;
        };
        const int opens = match(open), raises = match(realtime);
        if (!opens && !raises) return MapKey::None;
        return opens > raises ? MapKey::Open : MapKey::Realtime;
    }

    // Arm raises or lowers it; FullScreen opens that map, in place of a raised arm; Game leaves the key its game action.
    enum class KeyUse { Game, Arm, FullScreen };

    inline KeyUse UseFor(MapKey key, bool mOpensPipboy, bool raised, bool mapCanOpen) {
        if (key == MapKey::None) return KeyUse::Game;
        const bool arm = key == MapKey::Realtime || mOpensPipboy;
        if (!mapCanOpen && !(arm && raised)) return KeyUse::Game;
        return arm ? KeyUse::Arm : KeyUse::FullScreen;
    }

    // The Pip-Boy on the arm, or (in power armor) the map over the open gauntlet.
    enum class Glance { Pipboy, Hologram };

    struct PlayerState {
        bool dead = false;
        bool ragdoll = false;
        bool cameraBusy = false;      // VATS, kill-cam, furniture, dialogue or scripted camera
        bool dialogue = false;
        bool furniture = false;
        bool scripted = false;        // an idle, synced or scripted animation
        bool aiming = false;          // sighted or blocking
        bool reloading = false;
        bool attacking = false;       // firing or throwing
        bool controlsLocked = false;  // a quest or scene disabled moving or looking
        bool noScreen = false;        // no Pip-Boy screen on the 1st-person arm
        bool powerArmor = false;
        bool pipboyOpen = false;
        float secondsSincePipboyClosed = 1e9F;
    };

    // Long enough for the Pip-Boy's own close animation to finish before the arm comes back up.
    inline constexpr float kPipboyCloseSettleSecs = 1.0F;

    // Any of these lowers a raised arm at once. Getting in or out of power armor swaps the arm, so it ends the glance.
    inline bool Blocked(const PlayerState& s, Glance glance = Glance::Pipboy) {
        const bool wrongArm = glance == Glance::Pipboy ? s.noScreen || s.powerArmor : !s.powerArmor;
        return s.dead || s.ragdoll || s.cameraBusy || s.dialogue || s.furniture || s.scripted || s.aiming || s.reloading || s.attacking ||
               s.controlsLocked || wrongArm || s.pipboyOpen;
    }

    inline Glance GlanceFor(const PlayerState& s) { return s.powerArmor ? Glance::Hologram : Glance::Pipboy; }

    enum class Press { Raise, Nothing };

    // A press for the arm while it is lowered.
    inline Press OnPress(const PlayerState& s) {
        if (Blocked(s, GlanceFor(s)) || s.secondsSincePipboyClosed < kPipboyCloseSettleSecs) return Press::Nothing;
        return Press::Raise;
    }

    enum class ButtonUse { Pass, Lower, LowerAndPass, Block };

    // A game button by its control-map user event while the arm is up. Moving and looking pass; attacking and aiming
    // lower the arm and still act, so the shot isn't lost; reloading and jumping lower it instead of acting; the
    // Pip-Boy key does nothing.
    inline ButtonUse OnUserEvent(std::string_view userEvent) {
        if (userEvent == "PrimaryAttack" || userEvent == "SecondaryAttack") return ButtonUse::LowerAndPass;
        if (userEvent == "Reload" || userEvent == "Jump") return ButtonUse::Lower;
        if (userEvent == "Pipboy") return ButtonUse::Block;
        return ButtonUse::Pass;
    }
}
