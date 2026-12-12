#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string_view>
#include <vector>

namespace fo76mm::view::minimap {
    struct Point { double x, y; };

    constexpr std::uint32_t BorderColor(std::string_view mode, std::uint32_t hud) {
        return mode == "off" ? 0 : mode == "black" ? 0xFF000000u : hud;
    }

    struct Placement {
        double scale, size, margin, spanX, spanY;

        Placement(double width, double height, double sizeAt1080)
            : scale(std::min(height / 1080.0, width / 1280.0)), size(sizeAt1080 * scale), margin(24 * scale),
              spanX(std::max(0.0, width - size - 2 * margin)), spanY(std::max(0.0, height - size - 2 * margin)) {}

        Point Center(Point position) const {
            return {margin + size / 2 + position.x * spanX, margin + size / 2 + position.y * spanY};
        }
        Point Position(Point center) const {
            return {spanX > 0 ? std::clamp((center.x - margin - size / 2) / spanX, 0.0, 1.0) : 0.5,
                    spanY > 0 ? std::clamp((center.y - margin - size / 2) / spanY, 0.0, 1.0) : 0.5};
        }
    };

    struct Projection {
        double px, py, heading, unitsX, unitsY, radius, range;

        Point Screen(double x, double y) const {
            const double angle = heading * std::numbers::pi / 180.0;
            const double dx = (x - px) * unitsX * radius / range;
            const double dy = (y - py) * unitsY * radius / range;
            return {std::cos(angle) * dx + std::sin(angle) * dy,
                    -std::sin(angle) * dx + std::cos(angle) * dy};
        }
        Point Map(double x, double y) const {
            const double angle = heading * std::numbers::pi / 180.0;
            return {px + (std::cos(angle) * x - std::sin(angle) * y) * range / (unitsX * radius),
                    py + (std::sin(angle) * x + std::cos(angle) * y) * range / (unitsY * radius)};
        }
        Projection Reframe(double left, double top, double pixelWidth, double pixelHeight) const {
            return {(px - left) / pixelWidth, (py - top) / pixelHeight, heading,
                    unitsX * pixelWidth, unitsY * pixelHeight, radius, range};
        }
    };

    inline bool Contains(Point p, double radius, std::string_view shape, double margin = 0) {
        radius -= margin;
        if (radius <= 0) return false;
        if (shape == "circle") return std::hypot(p.x, p.y) <= radius;
        if (std::abs(p.x) > radius || std::abs(p.y) > radius) return false;
        if (shape != "rounded") return true;
        const double corner = radius * 0.2;
        return std::hypot(std::max(0.0, std::abs(p.x) - radius + corner),
                          std::max(0.0, std::abs(p.y) - radius + corner)) <= corner;
    }

    inline std::vector<Point> Boundary(double radius, std::string_view shape) {
        std::vector<Point> points;
        const double corner = shape == "circle" ? radius : shape == "rounded" ? radius * 0.2 : 0;
        for (int quadrant = 0; quadrant < 4; ++quadrant) {
            const double cx = (quadrant == 0 || quadrant == 3 ? 1 : -1) * (radius - corner);
            const double cy = (quadrant < 2 ? 1 : -1) * (radius - corner);
            for (int step = 0; step < (corner == radius ? 16 : corner > 0 ? 17 : 1); ++step) {
                const double angle = (quadrant + step / 16.0) * std::numbers::pi / 2;
                points.push_back({cx + corner * std::cos(angle), cy + corner * std::sin(angle)});
            }
        }
        return points;
    }

    inline double Area(const std::vector<Point>& points) {
        double twice = 0;
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto a = points[i], b = points[(i + 1) % points.size()];
            twice += a.x * b.y - b.x * a.y;
        }
        return std::abs(twice) / 2;
    }

    inline bool ClipLine(Point& a, Point& b, const std::vector<Point>& boundary) {
        double first = 0, last = 1;
        for (std::size_t i = 0; i < boundary.size(); ++i) {
            const auto p = boundary[i], q = boundary[(i + 1) % boundary.size()];
            const auto distance = [&](Point v) { return (q.x - p.x) * (v.y - p.y) - (q.y - p.y) * (v.x - p.x); };
            const double da = distance(a), db = distance(b);
            if (da < 0 && db < 0) return false;
            if ((da < 0) != (db < 0)) {
                const double t = da / (da - db);
                if (da < 0) first = std::max(first, t);
                else last = std::min(last, t);
                if (first > last) return false;
            }
        }
        const auto start = a, end = b;
        a = {std::lerp(start.x, end.x, first), std::lerp(start.y, end.y, first)};
        b = {std::lerp(start.x, end.x, last), std::lerp(start.y, end.y, last)};
        return true;
    }

    inline std::vector<Point> ClipToMap(std::vector<Point> points, const Projection& projection, double width, double height) {
        for (int edge = 0; edge < 4 && !points.empty(); ++edge) {
            const auto distance = [&](Point p) {
                const auto map = projection.Map(p.x, p.y);
                return edge == 0 ? map.x : edge == 1 ? width - map.x : edge == 2 ? map.y : height - map.y;
            };
            std::vector<Point> clipped;
            Point a = points.back();
            double da = distance(a);
            for (const auto b : points) {
                const double db = distance(b);
                if ((da >= 0) != (db >= 0)) {
                    const double t = da / (da - db);
                    clipped.push_back({std::lerp(a.x, b.x, t), std::lerp(a.y, b.y, t)});
                }
                if (db >= 0) clipped.push_back(b);
                a = b;
                da = db;
            }
            points = std::move(clipped);
        }
        return points;
    }
}
