#include "pch.h"
#include "map/TravelEstimator.h"

#include "GameIDs.h"
#include "map/TravelTime.h"

#include <algorithm>
#include <limits>

namespace fo76mm::travel_time {
    namespace {
        // The interior cell or worldspace the engine's door search counts a ref in.
        const RE::TESForm* SpaceOf(const RE::TESObjectREFR& ref, RE::TESWorldSpace* fallback) {
            const auto* cell = ref.GetParentCell();
            if (!cell) return fallback;
            if (cell->IsInterior()) return cell;
            return cell->worldSpace ? cell->worldSpace : fallback;
        }

        double Length(const RE::NiPoint3& a, const RE::NiPoint3& b) {
            return std::hypot(static_cast<double>(a.x - b.x), static_cast<double>(a.y - b.y), static_cast<double>(a.z - b.z));
        }

        struct PathingLocation {
            PathingLocation(void* pathing, RE::TESObjectREFR& ref) {
                static REL::Relocation<void* (*)(void*, void*, RE::TESObjectREFR*)> make{ids::PathingMakeLocation};
                make(pathing, data, &ref);
            }
            ~PathingLocation() {
                static REL::Relocation<void (*)(void*)> destroy{ids::PathingLocationDestroy};
                destroy(data);
            }
            alignas(16) std::byte data[sizeof(RE::BSPathingLocation)]{};
        };

        struct LockData {
            explicit LockData(RE::PlayerCharacter& player) {
                static REL::Relocation<void* (*)(void*, const RE::ObjectRefHandle*, bool)> make{ids::PathingLockDataCreate};
                const RE::ObjectRefHandle handle = player.GetHandle();
                make(data, &handle, true);
            }
            ~LockData() {
                static REL::Relocation<void (*)(void*)> destroy{ids::PathingLockDataDestroy};
                destroy(data);
            }
            alignas(16) std::byte data[0x60]{};  // the engine's is 0x48
        };
    }

    Estimator::Estimator() {
        auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* calendar = RE::Calendar::GetSingleton();
        auto* settings = RE::GameSettingCollection::GetSingleton();
        const auto* speed = settings ? settings->GetSetting("fFastTravelSpeedMult") : nullptr;
        if (!player || player->GetMountHandle().get() || !calendar || !calendar->timeScale || !speed) return;
        static REL::Relocation<float (*)(RE::Actor*)> getWalkSpeed{ids::ActorGetWalkSpeed};
        player_ = player;
        space_ = SpaceOf(*player, nullptr);
        walkSpeed_ = getWalkSpeed(player);
        speedMult_ = speed->GetFloat();
        timeScale_ = calendar->timeScale->value;
    }

    std::optional<double> Estimator::Distance(RE::TESObjectREFR& stop, RE::TESWorldSpace* world) {
        const auto* space = SpaceOf(stop, world);
        if (!space_ || !space) return std::nullopt;
        const RE::NiPoint3 start = player_->data.location;
        if (space == space_) return Length(start, stop.data.location);
        // The engine searches doors space by space, so its way into a space is the same for every ref in it.
        const auto [found, added] = routes_.try_emplace(space);
        auto& route = found->second;
        if (added) {
            static REL::Relocation<void**> singleton{ids::PathingSingleton};
            using BuildFn = bool (*)(void*, const void*, const void*, RE::TeleportPath*, std::int32_t, float, void*, std::int32_t);
            static REL::Relocation<BuildFn> build{ids::PathingBuildTeleportDoorPath};
            if (void* pathing = *singleton) {
                const PathingLocation from{pathing, *player_}, to{pathing, stop};
                LockData locks{*player_};
                RE::TeleportPath path{};
                if (build(pathing, from.data, to.data, &path, 0, 0.0F, locks.data, 0)) {
                    Route walked{0, start};
                    for (const auto& link : path.doors) {
                        if (!link.door) continue;
                        walked.length += Length(walked.exit, link.door->data.location);
                        walked.exit = link.doorTeleportLocation;
                    }
                    route = walked;
                }
            }
        }
        if (!route) return std::nullopt;
        return route->length + Length(route->exit, stop.data.location);
    }

    std::optional<double> Estimator::Minutes(RE::TESObjectREFR& marker, RE::TESWorldSpace* world) {
        if (!player_) return std::nullopt;
        // The player arrives at the nearest ref linked from the marker, which the engine measures to.
        constexpr int kMaxLinks = 16;
        double best = std::numeric_limits<double>::infinity();
        auto* link = marker.GetLinkedRef(nullptr);
        if (!link) best = Distance(marker, world).value_or(best);
        for (int i = 0; link && i < kMaxLinks; ++i, link = link->GetLinkedRef(nullptr))
            best = std::min(best, Distance(*link, world).value_or(best));
        // With no way there on foot, the engine lets no time pass.
        return GameMinutes(std::isfinite(best) ? best : 0, walkSpeed_, speedMult_, timeScale_);
    }
}
