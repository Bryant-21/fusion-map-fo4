#include "pch.h"
#include "map/InstantTravel.h"

#include "GameIDs.h"

#include <atomic>
#include <cstring>

namespace fo76mm::instant_travel {
    namespace {
        std::atomic_bool enabled = false;
        void (*fastTravel)(RE::PlayerCharacter*, RE::TESObjectREFR*, RE::PLAYER_TARGET_LOC*) = nullptr;

        // FastTravel turns this distance into the seconds it passes to the calendar, magic effects and actor updates.
        void FastTravel(RE::PlayerCharacter* player, RE::TESObjectREFR* marker, RE::PLAYER_TARGET_LOC* target) {
            if (enabled && target) target->fastTravelDist = 0.0F;
            fastTravel(player, marker, target);
        }
    }

    void SetEnabled(bool on) { enabled = on; }
    bool Enabled() { return enabled && fastTravel; }

    // A call-site patch, not a detour: FusionPapyrus already detours FastTravel itself, and this chains through it.
    void Install() {
        const auto site = ids::HandlePositionPlayerRequest.address() +
                          (REX::FModule::IsRuntimeOG() ? ids::FastTravelCallOG : ids::FastTravelCallAE);
        const auto* code = reinterpret_cast<const std::uint8_t*>(site);
        std::int32_t displacement = 0;
        std::memcpy(&displacement, code + 1, sizeof(displacement));
        if (code[0] != 0xE8 || site + 5 + displacement != ids::PlayerFastTravel.address()) {
            spdlog::warn("instant fast travel: HandlePositionPlayerRequest does not call FastTravel where expected; option unavailable");
            return;
        }
        auto& trampoline = REL::GetTrampoline();
        // Room for both of the plugin's call patches, here and in LiveMap, whichever installs first.
        if (trampoline.empty()) trampoline.create(28);
        fastTravel = reinterpret_cast<decltype(fastTravel)>(trampoline.write_call<5>(site, FastTravel));
    }
}
