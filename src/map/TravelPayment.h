#pragma once

namespace RE { class PlayerCharacter; class TESObjectREFR; }

namespace fo76mm::travel_payment {
    bool HasTravelAgent(RE::PlayerCharacter& player);
    bool Queue(RE::PlayerCharacter& player, RE::TESObjectREFR& destination, int cost);
    void Clear();
}
