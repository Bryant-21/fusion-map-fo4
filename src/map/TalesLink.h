#pragma once

#include "fusionframework/TalesMapContract.h"

#include <nlohmann/json.hpp>

// The map answers respawn choices through the message's reply callback.
namespace fo76mm::tales {
    // True when the map accepted it.
    bool Handle(const fusionframework::tales_map::Message& message);
    void OnPluginMessage(void* message);  // an F4SE::MessagingInterface::Message*, from Main.cpp's listener
}
