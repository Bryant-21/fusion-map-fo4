#pragma once
#include <nlohmann/json.hpp>
#include <cmath>

namespace fo76mm {
    inline bool ValidEventMapData(const nlohmann::json& data) {
        if (!data.is_object()) return false;
        for (const auto& [key, value] : data.items()) {
            if (key == "phase") {
                if (value != "starting" && value != "ending") return false;
            } else if (key == "remainingSeconds") {
                if (!value.is_number() || !std::isfinite(value.get<double>()) || value < 0 || value > 604800) return false;
            } else if (key == "difficulty") {
                if (!value.is_string() || value.get_ref<const std::string&>().size() > 128) return false;
            } else if (key == "rewards") {
                if (!value.is_array() || value.size() > 24) return false;
                for (const auto& reward : value)
                    if (!reward.is_string() || reward.get_ref<const std::string&>().empty() || reward.get_ref<const std::string&>().size() > 256) return false;
            } else return false;
        }
        return !data.contains("remainingSeconds") || data.contains("phase");
    }
}
