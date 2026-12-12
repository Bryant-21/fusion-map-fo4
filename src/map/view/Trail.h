#pragma once
#include "map/ExplorationTrail.h"
#include "map/view/ViewTransform.h"
#include <string>

namespace fo76mm::view {
    struct TrailLine { double ax, ay, bx, by; };
    std::vector<TrailLine> TrailLines(std::span<const trail::Point> points, const View& view, Viewport viewport);
    std::vector<trail::Point> TrailSelection(std::span<const trail::Point> points, std::uint32_t currentSession, bool all);
    double AdvanceTrail(std::span<const trail::Point> points, double cursor, double seconds, std::size_t end);
    std::string TrailDate(std::uint64_t timestamp, bool twelveHour = false);
    std::optional<std::uint64_t> ParseTrailDate(const std::string& date);
}
