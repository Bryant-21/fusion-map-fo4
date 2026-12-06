#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

namespace fo76mm::fog {
    inline constexpr int CellSize = 1024;
    inline constexpr int RevealRadius = 4096;
    inline constexpr std::size_t MaxCells = 262144, MaxWorlds = 1024;
    inline constexpr std::size_t MaxBytes = 4 + MaxWorlds * 8 + MaxCells * 8;
    struct Cell { std::int32_t x, y; };
    struct Rect { double left, top, right, bottom; };

    class History {
    public:
        void Reveal(std::uint32_t world, double x, double y);
        std::vector<Cell> Cells(std::uint32_t world) const;
        void Clear();
        std::uint64_t Revision() const { return revision_; }
        std::vector<std::uint8_t> Encode() const;
        bool Decode(std::span<const std::uint8_t> bytes,
                    const std::function<std::optional<std::uint32_t>(std::uint32_t)>& resolve);
    private:
        std::map<std::uint32_t, std::set<std::uint64_t>> worlds_;
        std::size_t count_ = 0;
        std::uint64_t revision_ = 0;
    };

    std::vector<std::uint8_t> Mask(std::span<const Rect> explored, double mapWidth, double mapHeight, int size = 512);
}
