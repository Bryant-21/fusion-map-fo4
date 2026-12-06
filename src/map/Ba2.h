#pragma once
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <unordered_set>

namespace fo76mm::ba2 {
    struct PathHash {
        std::uint32_t file{};
        std::uint32_t extension{};
        std::uint32_t directory{};
        bool operator==(const PathHash&) const = default;
    };

    // Bethesda's CRC32 (no pre/post inversion) over the lower-cased, backslash-separated path.
    PathHash HashPath(std::string_view path);

    // General ("GNRL") archives only; others add nothing.
    void CollectDirectories(const std::filesystem::path& archive, std::uint32_t extension,
                            std::unordered_set<std::uint32_t>& directories);
}
