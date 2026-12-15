#pragma once
#include "map/ExplorationTrail.h"
#include "map/view/ViewTransform.h"
#include <string>

namespace fo76mm::view {
    struct TrailPoint { double x, y; };
    using TrailStrip = std::vector<TrailPoint>;
    // Map position at `cursor` (point index + fraction) on the smoothed path; the drawn line and the replay dot share it.
    TrailPoint TrailAt(std::span<const trail::Point> points, double cursor);
    // The path from point `from` to `cursor` in screen space, split at breaks and where it repeats itself. `scale` is the line's.
    std::vector<TrailStrip> TrailLines(std::span<const trail::Point> points, std::size_t from, double cursor, const View& view,
                                       Viewport viewport, double scale = 1);
    std::vector<trail::Point> TrailSelection(std::span<const trail::Point> points, std::uint32_t currentSession, bool all);
    double AdvanceTrail(std::span<const trail::Point> points, double cursor, double seconds, std::size_t end);
    std::string TrailDate(std::uint64_t timestamp, bool twelveHour = false);
    std::optional<std::uint64_t> ParseTrailDate(const std::string& date);
}
