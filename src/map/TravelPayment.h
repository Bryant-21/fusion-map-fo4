#pragma once

namespace RE { class PlayerCharacter; class TESObjectREFR; }

namespace fo76mm::travel_payment {
    bool HasTravelAgent(RE::PlayerCharacter& player);
    // `anywhere`: the destination only settles on the way where the player comes out.
    bool Queue(RE::PlayerCharacter& player, RE::TESObjectREFR& destination, int cost, bool anywhere = false);
    void Charge(RE::PlayerCharacter& player, int amount);
    void Clear();
}
