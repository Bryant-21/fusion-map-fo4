#pragma once

#include <map>
#include <optional>

namespace fo76mm::travel_time {
    // The game time a fast travel from where the player stands would take. Game thread; make one per marker list.
    class Estimator {
    public:
        Estimator();
        // `world` is the marker's worldspace, for markers with no attached cell. Empty when the game's numbers could
        // not be read, or when a vertibird would fly the player there instead.
        std::optional<double> Minutes(RE::TESObjectREFR& marker, RE::TESWorldSpace* world);
        // Over open country, in units.
        std::optional<double> Minutes(double distance);

    private:
        struct Route {
            double length = 0;
            RE::NiPoint3 exit;
        };
        std::optional<double> Distance(RE::TESObjectREFR& stop, RE::TESWorldSpace* world);

        RE::PlayerCharacter* player_ = nullptr;
        const RE::TESForm* space_ = nullptr;
        double walkSpeed_ = 0, speedMult_ = 0, timeScale_ = 0;
        std::map<const RE::TESForm*, std::optional<Route>> routes_;
    };
}
