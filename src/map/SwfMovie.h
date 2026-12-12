#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <span>
#include <vector>

// Plays a script-free vector SWF (a quest's Vault Boy) without Scaleform: shapes, nested sprites, colour transforms and
// masks. Anything else in the file (bitmaps, morphs, text, filters, scripts) is left out.
namespace fo76mm::swf {
    struct Point {
        float x = 0, y = 0;
    };
    struct Matrix {
        float a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;
        Point operator()(Point p) const { return {p.x * a + p.y * c + tx, p.x * b + p.y * d + ty}; }
    };
    Matrix operator*(const Matrix& parent, const Matrix& child);

    struct Color {
        float r = 0, g = 0, b = 0, a = 0;
    };
    struct ColorTransform {
        Color mul{1, 1, 1, 1}, add{};
    };

    struct Edge {
        Point from, control, to;
        bool curve = false;
    };
    struct Paint {
        Color color;
        float width = 0;   // a stroke's, in shape units
        std::vector<Edge> edges;
    };
    struct Layer {
        std::vector<Paint> fills, strokes;
    };
    struct Rect {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    };
    struct Shape {
        Rect bounds;
        std::vector<Layer> layers;
    };

    struct Placement {
        std::uint16_t character = 0, clipDepth = 0;
        int born = 0;   // the frame of the parent's timeline it appeared on
        Matrix matrix;
        ColorTransform color;
    };
    using DisplayList = std::map<std::uint16_t, Placement>;   // by depth
    struct Sprite {
        std::vector<DisplayList> frames;
    };

    struct Image {
        int width = 0, height = 0;
        std::vector<std::uint8_t> rgba;   // straight alpha
    };

    class Movie {
    public:
        // Null when the file is not a movie this can play, or one with nothing to show.
        static std::shared_ptr<const Movie> Load(std::span<const std::byte> file);

        [[nodiscard]] float Fps() const { return fps_; }
        [[nodiscard]] Rect Bounds() const { return bounds_; }   // all its art over a loop, in twips
        [[nodiscard]] bool Colored() const { return colored_; }
        // `tick` counts frames since the movie started; every timeline loops on its own.
        [[nodiscard]] Image Render(std::uint32_t tick, int width, int height) const;

    private:
        friend class Parser;
        friend class Painter;
        [[nodiscard]] Rect Measure() const;
        [[nodiscard]] bool LooksColored() const;

        std::map<std::uint16_t, Shape> shapes_;
        std::map<std::uint16_t, Sprite> sprites_;   // 0 is the root timeline
        Rect stage_, bounds_;
        float fps_ = 30;
        bool colored_ = false;
    };
}
