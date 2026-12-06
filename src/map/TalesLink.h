#pragma once

#include "fusionframework/TalesMapContract.h"

#include <nlohmann/json.hpp>

#include <string_view>

// The map answers respawn choices through the message's reply callback.
namespace fo76mm::tales {
    // The contract op a message names, or "" for malformed JSON and unknown ops.
    inline std::string_view ParseOp(const char* json) {
        if (!json) return {};
        const auto parsed = nlohmann::json::parse(json, nullptr, false);
        if (!parsed.is_object() || !parsed.contains("op") || !parsed["op"].is_string()) return {};
        const auto& op = parsed["op"].get_ref<const std::string&>();
        for (const std::string_view known : {"reputation", "respawnOpen", "respawnClose", "notice", "infestations"})
            if (op == known) return known;
        return {};
    }

    // True when the map accepted it.
    bool Handle(const fusionframework::tales_map::Message& message);
    void OnPluginMessage(void* message);  // an F4SE::MessagingInterface::Message*, from Main.cpp's listener
}
