#pragma once
#include <algorithm>
#include <cmath>

namespace fo76mm::nearby_actor {
    inline int LegendaryStars(float b21Rank, float convertedRank, bool tagged) {
        // B21 marks actors rolled as non-legendary with -1.
        if (std::isfinite(b21Rank) && b21Rank < 0) return 0;
        for (const float rank : {b21Rank, convertedRank}) {
            if (std::isfinite(rank) && rank >= 1) return static_cast<int>(std::min(rank, 5.0F));
        }
        return tagged ? 1 : 0;
    }

    enum class Relation { Enemy, Neutral, Friendly };

    // `reaction` is the engine's FIGHT_REACTION: neutral 0, enemy 1, ally 2, friend 3.
    inline Relation RelationOf(bool hostile, bool teammate, int reaction) {
        if (hostile) return Relation::Enemy;
        if (teammate || reaction == 2 || reaction == 3) return Relation::Friendly;
        return reaction == 1 ? Relation::Enemy : Relation::Neutral;
    }

    // Enemies come from the compass alone: one the game has not detected is never given away.
    inline bool Listed(bool onCompass, bool dead, bool hasLoot, Relation relation) {
        if (dead) return hasLoot;
        return onCompass || relation != Relation::Enemy;
    }
}
