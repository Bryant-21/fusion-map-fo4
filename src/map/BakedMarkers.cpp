#include "map/BakedMarkers.h"

#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

namespace fo76mm::baked {
    std::vector<BakedMarker> Parse(std::string_view text) {
        const auto open = text.find('{');
        const auto close = text.rfind('}');
        if (open == std::string_view::npos || close == std::string_view::npos || close < open) return {};
        const auto root = nlohmann::json::parse(text.substr(open, close - open + 1), nullptr, false);
        std::vector<BakedMarker> out;
        if (!root.is_object() || !root.contains("markers") || !root["markers"].is_array()) return out;
        for (const auto& m : root["markers"]) {
            if (!m.is_object()) continue;
            BakedMarker b;
            b.id = m.value("id", "");
            b.name = m.value("name", "");
            b.sym = m.value("sym", "");
            b.px = m.value("px", 0.0);
            b.py = m.value("py", 0.0);
            b.ft = m.value("ft", true);
            if (!b.id.empty() && !b.sym.empty()) out.push_back(std::move(b));
        }
        return out;
    }

    std::vector<BakedMarker> Load(const std::filesystem::path& packDir) {
        for (const char* name : {"markers.json", "markers.js"}) {
            std::ifstream in(packDir / name, std::ios::binary);
            if (!in) continue;
            std::ostringstream text;
            text << in.rdbuf();
            return Parse(text.str());
        }
        return {};
    }
}
