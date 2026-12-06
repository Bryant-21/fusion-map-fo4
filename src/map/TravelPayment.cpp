#include "pch.h"
#include "map/TravelPayment.h"
#include "map/TravelCost.h"
#include <cmath>

namespace fo76mm::travel_payment {
    namespace {
        travel_cost::Payment payment;
        RE::TESWorldSpace* arrivalWorld{};
        RE::TESObjectCELL* arrivalInterior{};
        RE::NiPoint3 arrivalPosition;
        RE::TESObjectCELL* departureCell{};
        RE::NiPoint3 departurePosition;
        std::uintptr_t arrivalToken{};
        bool positioning{};
        RE::PLAYER_TARGET_LOC::ArrivalFunc_t* previousArrival{};
        void* previousArrivalData{};

        void Settle(std::uintptr_t token, bool requireMovement) {
            if (!payment.Matches(token)) return;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* cell = player ? player->GetParentCell() : nullptr;
            const bool moved = player && (cell != departureCell ||
                std::hypot(static_cast<double>(player->GetPositionX() - departurePosition.x),
                    static_cast<double>(player->GetPositionY() - departurePosition.y)) > 1.0 ||
                std::abs(player->GetPositionZ() - departurePosition.z) > 1.0F);
            const bool arrived = cell && (arrivalInterior ? cell == arrivalInterior : cell->worldSpace == arrivalWorld) &&
                std::hypot(static_cast<double>(player->GetPositionX() - arrivalPosition.x),
                    static_cast<double>(player->GetPositionY() - arrivalPosition.y)) <= 4096.0 && (!requireMovement || moved);
            const int amount = payment.Finish(token, arrived);
            if (!amount) { spdlog::warn("Travel: arrival not confirmed; no caps charged"); return; }
            auto* forms = RE::TESDataHandler::GetSingleton();
            auto* caps = forms ? forms->LookupForm<RE::TESObjectMISC>(0xF, "Fallout4.esm") : nullptr;
            if (caps) {
                RE::TESObjectREFR::RemoveItemData removal{caps, amount};
                player->RemoveItem(removal);
                spdlog::info("Travel: arrival confirmed, charged {} caps", amount);
            }
        }

        void OnArrival(void* data) {
            const auto token = reinterpret_cast<std::uintptr_t>(data);
            if (!payment.Matches(token)) return;
            if (previousArrival) previousArrival(previousArrivalData);
            Settle(token, false);
        }

        class ArrivalWatch : public RE::BSTEventSink<RE::PositionPlayerEvent> {
        public:
            static ArrivalWatch* Get() { static ArrivalWatch instance; return &instance; }
            RE::BSEventNotifyControl ProcessEvent(const RE::PositionPlayerEvent& event,
                RE::BSTEventSource<RE::PositionPlayerEvent>*) override {
                if (payment.Matches(arrivalToken)) {
                    if (event.type == RE::PositionPlayerEvent::kPrePositionPlayer) {
                        auto* player = RE::PlayerCharacter::GetSingleton();
                        positioning = player && player->GetParentCell() == departureCell &&
                            std::hypot(static_cast<double>(player->GetPositionX() - departurePosition.x),
                                static_cast<double>(player->GetPositionY() - departurePosition.y)) <= 256.0 &&
                            std::abs(player->GetPositionZ() - departurePosition.z) <= 256.0F;
                        if (!positioning) payment.Clear();
                    }
                    // The engine's loaded-3D fast-travel branch skips arrivalFunc.
                    if (event.type == RE::PositionPlayerEvent::kFinishPositionPlayer && positioning)
                        Settle(arrivalToken, true);
                }
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    bool HasTravelAgent(RE::PlayerCharacter& player) {
        auto* data = RE::TESDataHandler::GetSingleton();
        auto* perk = data ? data->LookupForm<RE::BGSPerk>(0x3BE30C, "SeventySix.esm") : nullptr;
        if (!perk) return false;
        RE::TESConditionItem condition{};
        condition.data.value = 1;
        condition.data.functionData.function = RE::SCRIPT_OUTPUT::kScript_HasPerk;
        condition.data.functionData.param[0] = perk;
        return condition.IsTrue(&player, &player);
    }

    bool Queue(RE::PlayerCharacter& player, RE::TESObjectREFR& destination, int cost) {
        if (player.queuedTargetLoc.isValid) return false;
        payment.Clear();
        if (cost) {
            auto* data = RE::TESDataHandler::GetSingleton();
            if (!data || !data->LookupForm<RE::TESObjectMISC>(0xF, "Fallout4.esm") || player.GetGoldAmount() < cost) return false;
            static_cast<RE::BSTEventSource<RE::PositionPlayerEvent>&>(player).RegisterSink(ArrivalWatch::Get());
        }
        const RE::ObjectRefHandle handle = destination.GetHandle();
        // CommonLib declares this handle by value; the engine dereferences a pointer.
        using QueueFn = void (*)(RE::PlayerCharacter*, const RE::ObjectRefHandle*, bool);
        static REL::Relocation<QueueFn> queue{RE::ID::PlayerCharacter::QueueFastTravel};
        queue(&player, &handle, true);
        auto& target = player.queuedTargetLoc;
        if (!target.isValid || target.fastTravelMarker != handle) return false;
        if (cost) {
            departureCell = player.GetParentCell();
            departurePosition = player.data.location;
            positioning = false;
            arrivalWorld = target.world;
            arrivalInterior = target.interior;
            arrivalPosition = target.location;
            previousArrival = target.arrivalFunc;
            previousArrivalData = target.arrivalFuncData;
            // The engine clears queuedTargetLoc before PositionPlayerEvent. Its copied arrival
            // callback belongs to this exact trip and runs only after the position operation.
            target.arrivalFunc = OnArrival;
            arrivalToken = payment.Start(cost);
            target.arrivalFuncData = reinterpret_cast<void*>(arrivalToken);
        }
        return true;
    }

    void Clear() { payment.Clear(); }
}
