#pragma once

#include <string>

namespace fo76mm::ui {
    // Posts to the game thread.
    void Native(std::string name, std::string payload = {});
}
