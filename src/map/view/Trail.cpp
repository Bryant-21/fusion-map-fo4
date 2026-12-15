#include "map/view/Trail.h"
#include "ui/UiText.h"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace fo76mm::view {
    namespace {
        // std::hypot is too slow here: a long trail is measured again on every frame of a pan.
        double Length(double x, double y) { return std::sqrt(x * x + y * y); }

        // Half the turn's direction, at most a third of the shorter side, so the curve cannot run past a corner.
        TrailPoint Handle(std::span<const trail::Point> points, std::size_t i) {
            if (i == 0 || i + 1 >= points.size() || points[i].start || points[i + 1].start) return {};
            const double ax = points[i].x - points[i - 1].x, ay = points[i].y - points[i - 1].y;
            const double bx = points[i + 1].x - points[i].x, by = points[i + 1].y - points[i].y;
            const double in = Length(ax, ay), out = Length(bx, by);
            if (in == 0 || out == 0) return {};
            const double reach = std::min(in, out) / 6;
            return {(ax / in + bx / out) * reach, (ay / in + by / out) * reach};
        }

        struct Curve {
            TrailPoint a, b, c, d;

            Curve(std::span<const trail::Point> points, std::size_t i) : a{points[i].x, points[i].y}, d{points[i + 1].x, points[i + 1].y} {
                const auto leave = Handle(points, i), arrive = Handle(points, i + 1);
                b = {a.x + leave.x, a.y + leave.y};
                c = {d.x - arrive.x, d.y - arrive.y};
            }
            TrailPoint At(double t) const {
                const double u = 1 - t, wa = u * u * u, wb = 3 * u * u * t, wc = 3 * u * t * t, wd = t * t * t;
                return {wa * a.x + wb * b.x + wc * c.x + wd * d.x, wa * a.y + wb * b.y + wc * c.y + wd * d.y};
            }
        };
    }

    TrailPoint TrailAt(std::span<const trail::Point> points, double cursor) {
        const auto i = static_cast<std::size_t>(cursor);
        if (i + 1 >= points.size() || points[i + 1].start) return {points[i].x, points[i].y};
        return Curve(points, i).At(cursor - static_cast<double>(i));
    }

    std::vector<TrailStrip> TrailLines(std::span<const trail::Point> points, std::size_t from, double cursor, const View& view,
                                       Viewport viewport, double scale) {
        const double spacing = 4 * scale, cellSize = 3 * scale, margin = 8 * scale;
        constexpr std::uint32_t kOwnTail = 3;   // a path's newest samples already cover its next cells
        // A path over an older line for at most kCrossing samples crosses it; one that leaves it for fewer than kStub never left.
        constexpr std::size_t kCrossing = 4, kStub = 10, kMaxStrip = 8192;   // ImGui indexes one polyline's vertices with 16 bits
        std::vector<TrailStrip> strips;
        TrailStrip strip, repeated, older, drawn;   // older: the point on the earlier line beside each repeated one
        std::size_t begun = 0;   // samples drawn before the current path
        bool branch = false;
        // The first drawn sample near each cell, from 1. The cells move with the map, or panning would make repeated stretches flicker.
        const auto columns = static_cast<std::size_t>(viewport.width / cellSize) + 16, rows = static_cast<std::size_t>(viewport.height / cellSize) + 16;
        const double left = std::fmod(view.tx, cellSize) - margin - 2 * cellSize, top = std::fmod(view.ty, cellSize) - margin - 2 * cellSize;
        std::vector<std::uint32_t> seen(columns * rows);

        const auto push = [&](TrailPoint p) {
            if (strip.size() > 1) {
                const auto a = strip[strip.size() - 2], b = strip.back();
                // A corner over 90 degrees joined in one strip would be drawn as a spike.
                const double turn = (b.x - a.x) * (p.x - b.x) + (b.y - a.y) * (p.y - b.y);
                if (turn < 0 || strip.size() == kMaxStrip) {
                    strips.push_back(std::move(strip));
                    strip = {b};
                    branch = turn < -0.9 * Length(b.x - a.x, b.y - a.y) * Length(p.x - b.x, p.y - b.y);
                }
            }
            strip.push_back(p);
        };
        const auto close = [&] {
            if (strip.size() > 1) strips.push_back(std::move(strip));
            strip.clear();
            branch = false;
        };
        const auto cross = [&] {
            if (repeated.size() <= kCrossing) for (const auto& p : repeated) push(p);
            repeated.clear();
            older.clear();
        };
        const auto finish = [&] { cross(); close(); begun = drawn.size(); };
        const auto add = [&](TrailPoint p) {
            if (!(p.x >= -margin && p.y >= -margin && p.x <= viewport.width + margin && p.y <= viewport.height + margin)) return finish();
            const auto& path = repeated.empty() ? strip : repeated;
            if (!path.empty() && Length(p.x - path.back().x, p.y - path.back().y) < cellSize) return;
            auto* cell = &seen[static_cast<std::size_t>((p.y - top) / cellSize) * columns + static_cast<std::size_t>((p.x - left) / cellSize)];
            if (*cell && (*cell <= begun || drawn.size() - *cell >= kOwnTail)) {
                repeated.push_back(p);
                older.push_back(drawn[*cell - 1]);
                if (repeated.size() == kCrossing + 1) {
                    if (branch && strip.size() < kStub) strip.clear();
                    else if (!strip.empty()) push(older.back());
                    close();
                }
                return;
            }
            drawn.push_back(p);
            for (auto* row : {cell - columns, cell, cell + columns})
                for (auto* mark = row - 1; mark <= row + 1; ++mark)
                    if (!*mark) *mark = static_cast<std::uint32_t>(drawn.size());
            if (repeated.size() > kCrossing) {
                strip = {older[older.size() - kCrossing]};
                branch = true;
            }
            cross();
            push(p);
        };

        TrailPoint a{};
        for (std::size_t i = from; i < points.size() && static_cast<double>(i) < cursor + 1; ++i) {
            TrailPoint b{};
            MapToScreen(view, points[i].x, points[i].y, b.x, b.y);
            const double length = Length(b.x - a.x, b.y - a.y), reach = margin + length / 8;
            if (i == from || points[i].start || !std::isfinite(length) ||
                std::max(a.x, b.x) < -reach || std::min(a.x, b.x) > viewport.width + reach ||
                std::max(a.y, b.y) < -reach || std::min(a.y, b.y) > viewport.height + reach) {
                finish();
            } else {
                const Curve curve(points, i - 1);
                const double end = std::min(1.0, cursor - static_cast<double>(i - 1));
                const int steps = static_cast<int>(std::clamp(std::ceil(length / spacing), 1.0, 4096.0));
                for (int step = 0; step <= steps; ++step) {
                    const auto at = curve.At(end * step / steps);
                    TrailPoint p{};
                    MapToScreen(view, at.x, at.y, p.x, p.y);
                    add(p);
                }
            }
            a = b;
        }
        finish();
        return strips;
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
