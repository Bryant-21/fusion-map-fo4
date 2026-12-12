#pragma once
#include <cstddef>
#include <limits>
#include <string>
#include <vector>

namespace fo76mm::gamefiles {
    // The loose file, else the highest-precedence texture BA2 holding it. Stops after maxBytes; empty when missing.
    std::vector<std::byte> Read(const std::string& path,
                                std::size_t maxBytes = std::numeric_limits<std::size_t>::max());

    // The archived copy only, skipping any loose override: the fallback when a replacer's loose file is unreadable.
    std::vector<std::byte> ReadArchived(const std::string& path,
                                        std::size_t maxBytes = std::numeric_limits<std::size_t>::max());

    bool HasTerrainLod(const std::string& worldEditorID);
}
