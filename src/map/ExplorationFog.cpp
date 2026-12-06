#include "map/ExplorationFog.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <type_traits>

namespace fo76mm::fog {
    namespace {
        std::uint64_t Key(std::int32_t x, std::int32_t y) {
            return std::uint64_t(std::bit_cast<std::uint32_t>(x)) << 32 | std::bit_cast<std::uint32_t>(y);
        }
    }

    void History::Reveal(std::uint32_t world, double x, double y) {
        if (!world || !std::isfinite(x) || !std::isfinite(y) || std::abs(x) > 1e7 || std::abs(y) > 1e7 ||
            (!worlds_.contains(world) && worlds_.size() >= MaxWorlds)) return;
        auto& cells = worlds_[world];
        const auto cx = static_cast<std::int32_t>(std::floor(x / CellSize));
        const auto cy = static_cast<std::int32_t>(std::floor(y / CellSize));
        constexpr int radius = RevealRadius / CellSize;
        for (int dy = -radius; dy <= radius; ++dy) for (int dx = -radius; dx <= radius; ++dx) {
            const double distanceX = (cx + dx + 0.5) * CellSize - x;
            const double distanceY = (cy + dy + 0.5) * CellSize - y;
            if (distanceX * distanceX + distanceY * distanceY > double(RevealRadius) * RevealRadius || count_ >= MaxCells) continue;
            if (cells.insert(Key(cx + dx, cy + dy)).second) { ++count_; ++revision_; }
        }
    }

    std::vector<Cell> History::Cells(std::uint32_t world) const {
        std::vector<Cell> result;
        const auto found = worlds_.find(world);
        if (found == worlds_.end()) return result;
        result.reserve(found->second.size());
        for (const auto key : found->second)
            result.push_back({std::bit_cast<std::int32_t>(std::uint32_t(key >> 32)), std::bit_cast<std::int32_t>(std::uint32_t(key))});
        return result;
    }

    void History::Clear() { worlds_.clear(); count_ = 0; ++revision_; }

    std::vector<std::uint8_t> History::Encode() const {
        std::vector<std::uint8_t> bytes;
        bytes.reserve(4 + worlds_.size() * 8 + count_ * 8);
        const auto write = [&bytes](auto value) {
            for (std::size_t i = 0; i < sizeof(value); ++i) bytes.push_back(std::uint8_t(value >> (8 * i)));
        };
        write(static_cast<std::uint32_t>(worlds_.size()));
        for (const auto& [world, cells] : worlds_) {
            write(world);
            write(static_cast<std::uint32_t>(cells.size()));
            for (const auto key : cells) write(key);
        }
        return bytes;
    }

    bool History::Decode(std::span<const std::uint8_t> bytes,
                         const std::function<std::optional<std::uint32_t>(std::uint32_t)>& resolve) {
        if (bytes.size() > MaxBytes) return false;
        std::size_t offset = 0, total = 0;
        const auto read = [&bytes, &offset](auto& value) {
            if (bytes.size() - offset < sizeof(value)) return false;
            std::uint64_t number = 0;
            for (std::size_t i = 0; i < sizeof(value); ++i) number |= std::uint64_t(bytes[offset++]) << (8 * i);
            value = static_cast<std::remove_reference_t<decltype(value)>>(number);
            return true;
        };
        std::map<std::uint32_t, std::set<std::uint64_t>> loaded;
        std::uint32_t worlds = 0;
        if (!read(worlds) || worlds > MaxWorlds) return false;
        for (std::uint32_t w = 0; w < worlds; ++w) {
            std::uint32_t world = 0, count = 0;
            if (!read(world) || !world || !read(count) || count > MaxCells - total) return false;
            total += count;
            const auto resolved = resolve(world);
            for (std::uint32_t c = 0; c < count; ++c) {
                std::uint64_t key = 0;
                if (!read(key)) return false;
                if (resolved && *resolved) loaded[*resolved].insert(key);
            }
        }
        if (offset != bytes.size()) return false;
        worlds_ = std::move(loaded);
        count_ = 0;
        for (const auto& [_, cells] : worlds_) count_ += cells.size();
        ++revision_;
        return true;
    }

    std::vector<std::uint8_t> Mask(std::span<const Rect> explored, double mapWidth, double mapHeight, int size) {
        if (!std::isfinite(mapWidth) || !std::isfinite(mapHeight) || mapWidth <= 0 || mapHeight <= 0 || size < 1 || size > 1024) return {};
        std::vector<std::uint8_t> pixels(static_cast<std::size_t>(size) * size * 4);
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            pixels[i] = 8; pixels[i + 1] = 12; pixels[i + 2] = 14; pixels[i + 3] = 235;
        }
        for (const auto& rect : explored) {
            if (!std::isfinite(rect.left) || !std::isfinite(rect.top) || !std::isfinite(rect.right) || !std::isfinite(rect.bottom)) continue;
            const int left = static_cast<int>(std::clamp(std::floor(rect.left / mapWidth * size), 0.0, double(size)));
            const int top = static_cast<int>(std::clamp(std::floor(rect.top / mapHeight * size), 0.0, double(size)));
            const int right = static_cast<int>(std::clamp(std::ceil(rect.right / mapWidth * size), 0.0, double(size)));
            const int bottom = static_cast<int>(std::clamp(std::ceil(rect.bottom / mapHeight * size), 0.0, double(size)));
            for (int y = top; y < bottom; ++y) for (int x = left; x < right; ++x) pixels[(y * size + x) * 4 + 3] = 0;
        }
        return pixels;
    }
}
