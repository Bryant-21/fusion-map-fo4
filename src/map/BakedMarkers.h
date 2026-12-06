#pragma once
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace fo76mm {
    struct BakedMarker {
        std::string id;
        std::string name;
        std::string sym;
        double px = 0.0;
        double py = 0.0;
        bool ft = true;
    };

    namespace baked {
        // Plain JSON or the legacy "window.MAP_DATA = {...};" wrapper.
        std::vector<BakedMarker> Parse(std::string_view text);
        std::vector<BakedMarker> Load(const std::filesystem::path& packDir);
    }
}
