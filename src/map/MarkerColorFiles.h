#pragma once

#include "map/view/MarkerColors.h"

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace fo76mm::marker_colors {
    // No value, and the reason in `problems`, when the file has no usable colour. Entries that make no sense are
    // skipped and named there too.
    std::optional<view::MarkerColorSet> Parse(std::string_view text, const std::string& id, std::vector<std::string>& problems);

    // Loads the folder's .toml files when any changed since the last call. Game thread.
    void Reload(const std::filesystem::path& folder);
}
