#pragma once

#include <fusionui/MapMarkerKeys.h>

#include <string_view>

namespace fo76mm::view {
    // `key` is the drawn icon (fusionui::map_markers::IconKey), not the FO4 symbol: stems depend on the art.
    using fusionui::map_markers::HasStemTip;

    inline float IconCenterY(std::string_view key, float y, float size) { return HasStemTip(key) ? y - size / 2 : y; }

    // Stemmed icons rise from the position and are narrower than tall; Starfield's pins are nearly square.
    inline bool HitsIcon(std::string_view key, float dx, float dy, float size, float slop) {
        if (!HasStemTip(key)) return false;
        const float half = size * (key.starts_with("sf_") ? 0.45F : 0.3F) + slop;
        return dx >= -half && dx <= half && dy >= -size - slop && dy <= slop;
    }
}
