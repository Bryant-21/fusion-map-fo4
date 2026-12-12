#pragma once

#include <nlohmann/json.hpp>

namespace fo76mm {
    // Adds the player's level, health and equipped weapon to a setMapStatus payload. Game thread.
    void AddCharacterInfo(nlohmann::json& status, RE::PlayerCharacter& player);
}
