#pragma once
#include <cstddef>
#include <filesystem>
#include <span>

namespace fo76mm::imgsize {
    // RE-free (no CommonLibF4) so it is unit-testable.
    bool Read(const std::filesystem::path& path, int& w, int& h);

    // Needs at least the first 20 bytes.
    bool ReadDdsHeader(std::span<const std::byte> bytes, int& w, int& h);
}
