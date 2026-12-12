#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <span>
#include <utility>
#include <vector>

// The heights that separate an interior's floors, from its walkable (navmesh) triangles. Only floors that lie over one
// another are separated: a cave that climbs without crossing itself is one floor.
namespace fo76mm::floors {
    struct Point {
        float x = 0, y = 0, z = 0;
    };
    using Triangle = std::array<Point, 3>;

    constexpr float kColumn = 128;       // sample spacing
    constexpr float kStorey = 160;       // least height between two floors
    constexpr float kBelowFloor = 24;    // a cut passes at least this far under the floor above it
    constexpr float kHeadroom = 96;      // and this far over the one below, which keeps its walls
    constexpr float kStep = 16;
    constexpr std::size_t kMinColumns = 12, kMaxSamples = 400'000, kMaxCuts = 15;

    // Ascending; floor i lies between cuts i - 1 and i. Empty: one floor.
    inline std::vector<float> Cuts(std::span<const Triangle> triangles) {
        std::map<std::pair<int, int>, std::vector<float>> columns;
        std::size_t samples = 0;
        for (const auto& [a, b, c] : triangles) {
            const double area = (double(b.x) - a.x) * (double(c.y) - a.y) - (double(c.x) - a.x) * (double(b.y) - a.y);
            const auto low = [](float u, float v, float w) { return static_cast<int>(std::ceil(std::min({u, v, w}) / kColumn)); };
            const auto high = [](float u, float v, float w) { return static_cast<int>(std::floor(std::max({u, v, w}) / kColumn)); };
            bool usable = std::abs(area) > 1;
            for (const auto& p : {a, b, c})
                for (const float v : {p.x, p.y, p.z}) usable = usable && std::abs(v) < 1e6F;
            if (!usable) continue;
            for (int x = low(a.x, b.x, c.x); x <= high(a.x, b.x, c.x); ++x)
                for (int y = low(a.y, b.y, c.y); y <= high(a.y, b.y, c.y); ++y) {
                    if (++samples > kMaxSamples) return {};
                    const double px = x * double(kColumn), py = y * double(kColumn);
                    const double v = ((px - a.x) * (double(c.y) - a.y) - (double(c.x) - a.x) * (py - a.y)) / area;
                    const double w = ((double(b.x) - a.x) * (py - a.y) - (px - a.x) * (double(b.y) - a.y)) / area;
                    if (v < 0 || w < 0 || v + w > 1) continue;
                    columns[{x, y}].push_back(static_cast<float>(a.z + v * (double(b.z) - a.z) + w * (double(c.z) - a.z)));
                }
        }
        if (columns.empty()) return {};
        std::vector<std::pair<float, float>> stacked;  // where a cut would part a column's two neighbouring floors
        std::vector<float> walked;
        for (auto& [_, heights] : columns) {
            std::ranges::sort(heights);
            for (std::size_t i = 0; i < heights.size(); ++i) {
                if (i && heights[i] - heights[i - 1] < kStep) continue;
                walked.push_back(heights[i]);
                if (i && heights[i] - heights[i - 1] >= kStorey) stacked.emplace_back(heights[i - 1] + kHeadroom, heights[i] - kBelowFloor);
            }
        }
        const auto [bottom, top] = std::ranges::minmax(walked);
        const auto bin = [bottom](float z) { return static_cast<int>(std::floor((z - bottom) / kStep)); };
        const int bins = bin(top) + 1;
        if (bins > 10'000) return {};
        std::vector<int> cost(static_cast<std::size_t>(bins));
        for (const float z : walked)
            for (int i = std::max(0, bin(z - kBelowFloor)); i < std::min(bins, bin(z + kHeadroom)); ++i) ++cost[static_cast<std::size_t>(i)];
        const int wanted = static_cast<int>(std::max(kMinColumns, columns.size() / 25));
        std::vector<float> cuts;
        while (cuts.size() < kMaxCuts) {
            std::vector<int> gain(static_cast<std::size_t>(bins));
            for (const auto& [from, to] : stacked)
                for (int i = std::max(0, bin(from)); i < std::min(bins, bin(to)); ++i) ++gain[static_cast<std::size_t>(i)];
            int best = -1, score = wanted - 1;
            for (int i = 0; i < bins; ++i) {
                const float z = bottom + static_cast<float>(i) * kStep;
                const int value = gain[static_cast<std::size_t>(i)] - cost[static_cast<std::size_t>(i)];
                // The highest of equals shows the most of the floor under it.
                if (value >= std::max(score, wanted) && std::ranges::none_of(cuts, [z](float cut) { return std::abs(cut - z) < kStorey; })) {
                    best = i;
                    score = value;
                }
            }
            if (best < 0) break;
            const float z = bottom + static_cast<float>(best) * kStep;
            cuts.push_back(z);
            std::erase_if(stacked, [&](const auto& pair) { return bin(pair.first) <= best && best < bin(pair.second); });
        }
        std::ranges::sort(cuts);
        return cuts;
    }

    inline int FloorAt(std::span<const float> cuts, float z) {
        return static_cast<int>(std::ranges::upper_bound(cuts, z) - cuts.begin());
    }

    // The player's floor. Going down takes a little more than the cut, so stairs do not flicker between two.
    inline int Follow(std::span<const float> cuts, float z, int current) {
        const int floor = FloorAt(cuts, z);
        return floor < current && FloorAt(cuts, z + 48) >= current ? current : floor;
    }
}
