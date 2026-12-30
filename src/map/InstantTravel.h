#pragma once

// Map Options -> Gameplay -> Instant fast travel: every fast travel, from any map, passes no game time.
namespace fo76mm::instant_travel {
    void Install();
    void SetEnabled(bool enabled);
    bool Enabled();
}
