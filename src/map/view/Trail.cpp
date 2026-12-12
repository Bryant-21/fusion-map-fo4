#include "map/view/Trail.h"
#include "ui/UiText.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <unordered_set>

namespace fo76mm::view {
    std::vector<TrailLine> TrailLines(std::span<const trail::Point> points, const View& view, Viewport viewport) {
        std::vector<TrailLine> lines;
        std::unordered_set<std::uint64_t> drawn;
        double ax = 0, ay = 0;
        bool havePrevious = false;
        for (const auto& point : points) {
            double bx = 0, by = 0;
            MapToScreen(view, point.x, point.y, bx, by);
            if (!std::isfinite(bx) || !std::isfinite(by)) { havePrevious = false; continue; }
            if (!havePrevious || point.start) {
                ax = bx; ay = by; havePrevious = true;
                continue;
            }
            if (std::hypot(bx - ax, by - ay) < 1) continue;
            const double dx = bx - ax, dy = by - ay;
            double begin = 0, end = 1;
            const auto clip = [&](double p, double q) {
                if (p == 0) return q >= 0;
                const double t = q / p;
                if (p < 0) begin = std::max(begin, t);
                else end = std::min(end, t);
                return begin <= end;
            };
            if (clip(-dx, ax) && clip(dx, viewport.width - ax) && clip(-dy, ay) && clip(dy, viewport.height - ay)) {
                const TrailLine line{ax + begin * dx, ay + begin * dy, ax + end * dx, ay + end * dy};
                const auto cell = [](double x, double y) {
                    return (static_cast<std::uint32_t>(std::clamp(x / 2, 0.0, 65535.0)) << 16) |
                           static_cast<std::uint32_t>(std::clamp(y / 2, 0.0, 65535.0));
                };
                const auto a = cell(line.ax, line.ay), b = cell(line.bx, line.by);
                const auto key = (static_cast<std::uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
                if (drawn.insert(key).second) lines.push_back(line);
            }
            ax = bx; ay = by;
        }
        return lines;
    }

    std::vector<trail::Point> TrailSelection(std::span<const trail::Point> points, std::uint32_t currentSession, bool all) {
        std::vector<trail::Point> selected;
        bool start = true;
        for (auto point : points) {
            if (!all && point.session != currentSession) { start = true; continue; }
            point.start = point.start || start;
            selected.push_back(point);
            start = false;
        }
        return selected;
    }

    double AdvanceTrail(std::span<const trail::Point> points, double cursor, double seconds, std::size_t end) {
        if (points.empty()) return 0;
        end = std::min(end, points.size() - 1);
        cursor = std::clamp(cursor, 0.0, static_cast<double>(end));
        while (seconds > 0 && cursor < end) {
            const auto index = static_cast<std::size_t>(cursor);
            const auto& a = points[index];
            const auto& b = points[index + 1];
            const double delta = b.timestamp >= a.timestamp ? static_cast<double>(b.timestamp - a.timestamp) : 0;
            const double duration = b.start || a.session != b.session || delta > 60 ? 1 : std::max(1.0, delta);
            const double remaining = (index + 1 - cursor) * duration;
            if (seconds < remaining) return cursor + seconds / duration;
            seconds -= remaining;
            cursor = static_cast<double>(index + 1);
        }
        return cursor;
    }

    std::string TrailDate(std::uint64_t timestamp, bool twelveHour) {
        const auto time = static_cast<std::time_t>(timestamp);
        std::tm local{};
        if (localtime_s(&local, &time) != 0) return i18n::Text("Unknown date");
        char text[32]{};
        std::strftime(text, sizeof(text), twelveHour ? "%Y-%m-%d %I:%M:%S " : "%Y-%m-%d %H:%M:%S", &local);
        return twelveHour ? text + (local.tm_hour < 12 ? i18n::Text("AM") : i18n::Text("PM")) : std::string(text);
    }

    std::optional<std::uint64_t> ParseTrailDate(const std::string& date) {
        std::tm local{};
        local.tm_isdst = -1;
        std::istringstream input(date);
        input >> std::get_time(&local, "%Y-%m-%d %H:%M:%S");
        if (input.fail() || !input.eof()) return {};
        const auto time = std::mktime(&local);
        if (time < 0 || TrailDate(static_cast<std::uint64_t>(time)) != date) return {};
        return static_cast<std::uint64_t>(time);
    }
}
