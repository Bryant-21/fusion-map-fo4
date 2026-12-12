#include "pch.h"
#include "map/CharacterInfo.h"
#include "map/TextEncoding.h"

#include <cmath>

namespace fo76mm {
    namespace {
        std::string WeaponName(RE::PlayerCharacter& player) {
            RE::BGSObjectInstance equipped{nullptr, nullptr};
            player.GetEquippedItem(&equipped, RE::BGSEquipIndex{0});
            auto* weapon = equipped.object ? equipped.object->As<RE::TESObjectWEAP>() : nullptr;
            // Bare fists are a weapon the game does not list as playable.
            if (!weapon || !weapon->GetPlayable(equipped.instanceData.get())) return {};
            if (auto* inventory = player.inventoryList) {
                RE::BSAutoReadLock lock{inventory->rwLock};
                for (const auto& item : inventory->data) {
                    if (item.object != weapon) continue;
                    std::uint32_t index = 0;
                    for (auto* stack = item.stackData.get(); stack; stack = stack->nextStack.get(), ++index) {
                        const char* name = stack->IsEquipped() ? item.GetDisplayFullName(index) : nullptr;
                        if (name && *name) return text::GameToUtf8(name);
                    }
                }
            }
            const auto name = RE::TESFullName::GetFullName(*weapon);
            return text::GameToUtf8(std::string(name).c_str());
        }
    }

    void AddCharacterInfo(nlohmann::json& status, RE::PlayerCharacter& player) {
        status["level"] = player.GetLevel();
        if (const auto* values = RE::ActorValue::GetSingleton(); values && values->health) {
            const float health = player.GetActorValue(*values->health);
            const float maximum = player.GetPermanentActorValue(*values->health) +
                                  player.GetModifier(RE::ACTOR_VALUE_MODIFIER::kTemporary, *values->health);
            if (std::isfinite(health) && std::isfinite(maximum)) {
                status["health"] = std::max(0.0F, std::round(health));
                status["maxHealth"] = std::max(0.0F, std::round(maximum));
            }
        }
        status["weapon"] = WeaponName(player);
    }
}
