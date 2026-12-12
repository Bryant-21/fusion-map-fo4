#include "map/SwfMovie.h"

#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <optional>
#include <stdexcept>

namespace fo76mm::swf {
    namespace {
        // Installed files are untrusted: these bound the memory and time a broken one can cost.
        constexpr std::size_t kMaxBytes = 32u << 20, kMaxEdges = 2'000'000, kMaxPlacements = 500'000, kMaxWork = 20'000'000;
        constexpr int kMaxNesting = 12, kMaxDraws = 4000, kMeasuredTicks = 600;

        struct Reader {
            std::span<const std::byte> data;
            std::size_t at = 0;
            unsigned bit = 0;

            std::uint8_t U8() {
                Align();
                if (at >= data.size()) throw std::runtime_error("truncated");
                return static_cast<std::uint8_t>(data[at++]);
            }
            std::uint16_t U16() {
                const auto low = U8();
                return static_cast<std::uint16_t>(low | U8() << 8);
            }
            std::uint32_t U32() {
                const std::uint32_t low = U16();
                return low | static_cast<std::uint32_t>(U16()) << 16;
            }
            std::span<const std::byte> Take(std::size_t count) {
                Align();
                if (count > data.size() - at) throw std::runtime_error("truncated");
                at += count;
                return data.subspan(at - count, count);
            }
            void Text() {
                while (U8()) {}
            }
            void Align() {
                if (bit) ++at, bit = 0;
            }
            std::uint32_t Bits(unsigned count) {
                std::uint32_t value = 0;
                while (count--) {
                    if (at >= data.size()) throw std::runtime_error("truncated");
                    value = value << 1 | (static_cast<unsigned>(data[at]) >> (7 - bit) & 1);
                    if (++bit == 8) bit = 0, ++at;
                }
                return value;
            }
            float Signed(unsigned count) {
                if (!count) return 0;
                const auto value = Bits(count);
                return static_cast<float>(static_cast<std::int32_t>(value << (32 - count)) >> (32 - count));
            }
            Rect ReadRect() {
                Align();
                const auto bits = Bits(5);
                Rect r;
                r.x0 = Signed(bits), r.x1 = Signed(bits), r.y0 = Signed(bits), r.y1 = Signed(bits);
                Align();
                return r;
            }
            Matrix ReadMatrix() {
                Align();
                Matrix m;
                if (Bits(1)) {
                    const auto bits = Bits(5);
                    m.a = Signed(bits) / 65536, m.d = Signed(bits) / 65536;
                }
                if (Bits(1)) {
                    const auto bits = Bits(5);
                    m.b = Signed(bits) / 65536, m.c = Signed(bits) / 65536;
                }
                const auto bits = Bits(5);
                m.tx = Signed(bits), m.ty = Signed(bits);
                Align();
                return m;
            }
            ColorTransform ReadColorTransform() {
                Align();
                ColorTransform t;
                const bool add = Bits(1), mul = Bits(1);
                const auto bits = Bits(4);
                if (mul) for (float* v : {&t.mul.r, &t.mul.g, &t.mul.b, &t.mul.a}) *v = Signed(bits) / 256;
                if (add) for (float* v : {&t.add.r, &t.add.g, &t.add.b, &t.add.a}) *v = Signed(bits) / 255;
                Align();
                return t;
            }
            Color ReadColor(bool alpha) {
                Color c;
                c.r = U8() / 255.0F, c.g = U8() / 255.0F, c.b = U8() / 255.0F;
                c.a = alpha ? U8() / 255.0F : 1.0F;
                return c;
            }
        };

        ColorTransform operator*(const ColorTransform& parent, const ColorTransform& child) {
            ColorTransform t;
            for (float Color::* v : {&Color::r, &Color::g, &Color::b, &Color::a}) {
                t.mul.*v = parent.mul.*v * child.mul.*v;
                t.add.*v = parent.mul.*v * child.add.*v + parent.add.*v;
            }
            return t;
        }

        Color Apply(const ColorTransform& t, Color c) {
            for (float Color::* v : {&Color::r, &Color::g, &Color::b, &Color::a}) c.*v = std::clamp(c.*v * t.mul.*v + t.add.*v, 0.0F, 1.0F);
            return c;
        }

        void Extend(std::optional<Rect>& out, Point p) {
            if (!std::isfinite(p.x) || !std::isfinite(p.y)) return;
            if (!out) out = Rect{p.x, p.y, p.x, p.y};
            *out = {std::min(out->x0, p.x), std::min(out->y0, p.y), std::max(out->x1, p.x), std::max(out->y1, p.y)};
        }

        std::vector<std::byte> Inflate(std::span<const std::byte> packed, std::size_t size) {
            if (size > kMaxBytes) throw std::runtime_error("too large");
            std::vector<std::byte> out(size);
            auto length = static_cast<uLongf>(size);
            if (uncompress(reinterpret_cast<Bytef*>(out.data()), &length, reinterpret_cast<const Bytef*>(packed.data()),
                           static_cast<uLong>(packed.size())) != Z_OK)
                throw std::runtime_error("inflate");
            out.resize(length);
            return out;
        }
    }

    Matrix operator*(const Matrix& p, const Matrix& c) {
        return {p.a * c.a + p.c * c.b,         p.b * c.a + p.d * c.b,         p.a * c.c + p.c * c.d, p.b * c.c + p.d * c.d,
                p.a * c.tx + p.c * c.ty + p.tx, p.b * c.tx + p.d * c.ty + p.ty};
    }

    class Parser {
    public:
        explicit Parser(Movie& movie) : movie_(movie) {}

        void Timeline(Reader& in, std::uint16_t id, int nesting) {
            auto& frames = movie_.sprites_[id].frames;
            DisplayList list;
            while (in.at < in.data.size()) {
                const auto header = in.U16();
                std::size_t length = header & 63;
                if (length == 63) length = in.U32();
                Reader tag{in.Take(length)};
                switch (header >> 6) {
                case 0: return;
                case 1:
                    if ((placements_ += list.size() + 1) > kMaxPlacements) throw std::runtime_error("too many frames");
                    frames.push_back(list);
                    break;
                case 2: ReadShape(tag, 1); break;
                case 22: ReadShape(tag, 2); break;
                case 32: ReadShape(tag, 3); break;
                case 83: ReadShape(tag, 4); break;
                case 5: tag.U16(); [[fallthrough]];
                case 28: list.erase(tag.U16()); break;
                case 26: Place(tag, list, static_cast<int>(frames.size()), false); break;
                case 70: Place(tag, list, static_cast<int>(frames.size()), true); break;
                case 39:
                    // A sprite's own timeline cannot define another.
                    if (nesting == 0) {
                        const auto sprite = tag.U16();
                        tag.U16();
                        if (sprite && !movie_.sprites_.contains(sprite)) Timeline(tag, sprite, 1);
                    }
                    break;
                default: break;
                }
            }
        }

    private:
        static void Place(Reader& in, DisplayList& list, int frame, bool third) {
            const auto flags = in.U8();
            const auto flags2 = third ? in.U8() : std::uint8_t{};
            const auto depth = in.U16();
            const bool hasCharacter = flags & 0x02;
            if ((flags2 & 0x08) || ((flags2 & 0x10) && hasCharacter)) in.Text();
            const auto found = list.find(depth);
            if (!hasCharacter && found == list.end()) return;
            Placement p;
            if ((flags & 0x01) && found != list.end()) p = found->second;
            if (hasCharacter) {
                const auto character = in.U16();
                if (character != p.character) p.born = frame;
                p.character = character;
            }
            if (flags & 0x04) p.matrix = in.ReadMatrix();
            if (flags & 0x08) p.color = in.ReadColorTransform();
            if (flags & 0x10) in.U16();
            if (flags & 0x20) in.Text();
            if (flags & 0x40) p.clipDepth = in.U16();
            list[depth] = p;
        }

        static Color ReadFill(Reader& in, int version) {
            const bool alpha = version >= 3;
            const auto type = in.U8();
            if (type == 0) return in.ReadColor(alpha);
            if (type == 0x10 || type == 0x12 || type == 0x13) {
                in.ReadMatrix();
                const int count = in.U8() & 15;
                Color sum;
                for (int i = 0; i < count; ++i) {
                    in.U8();
                    const auto c = in.ReadColor(alpha);
                    sum.r += c.r, sum.g += c.g, sum.b += c.b, sum.a += c.a;
                }
                if (type == 0x13) in.U16();
                // shortcut: a gradient is its average colour; map it through its matrix if art that leans on one turns up.
                const float n = static_cast<float>(std::max(count, 1));
                return {sum.r / n, sum.g / n, sum.b / n, sum.a / n};
            }
            if (type < 0x40 || type > 0x43) throw std::runtime_error("fill");
            in.U16();
            in.ReadMatrix();
            return {};
        }

        static std::size_t Count(Reader& in) {
            const std::size_t count = in.U8();
            return count == 0xFF ? in.U16() : count;
        }

        static Layer ReadStyles(Reader& in, int version) {
            Layer layer;
            for (auto n = Count(in); n--;) {
                layer.fills.push_back({ReadFill(in, version), 0, {}});
            }
            for (auto n = Count(in); n--;) {
                Paint stroke;
                stroke.width = in.U16();
                if (version < 4) {
                    stroke.color = in.ReadColor(version >= 3);
                } else {
                    const auto flags = in.U8();
                    in.U8();
                    if ((flags >> 4 & 3) == 2) in.U16();
                    stroke.color = flags & 0x08 ? ReadFill(in, version) : in.ReadColor(true);
                }
                layer.strokes.push_back(std::move(stroke));
            }
            return layer;
        }

        void ReadShape(Reader& in, int version) {
            const auto id = in.U16();
            Shape shape;
            shape.bounds = in.ReadRect();
            if (version == 4) {
                in.ReadRect();
                in.U8();
            }
            Layer layer = ReadStyles(in, version);
            auto fillBits = in.Bits(4), lineBits = in.Bits(4);
            std::size_t fill0 = 0, fill1 = 0, line = 0;
            Point pen;
            const auto add = [&](Edge e) {
                if (++edges_ > kMaxEdges) throw std::runtime_error("too many edges");
                pen = e.to;
                if (fill1 && fill1 <= layer.fills.size()) layer.fills[fill1 - 1].edges.push_back(e);
                if (line && line <= layer.strokes.size()) layer.strokes[line - 1].edges.push_back(e);
                if (fill0 && fill0 <= layer.fills.size()) {
                    std::swap(e.from, e.to);
                    layer.fills[fill0 - 1].edges.push_back(e);
                }
            };
            for (;;) {
                if (!in.Bits(1)) {
                    const auto flags = in.Bits(5);
                    if (!flags) break;
                    if (flags & 1) {
                        const auto bits = in.Bits(5);
                        pen.x = in.Signed(bits);
                        pen.y = in.Signed(bits);
                    }
                    std::optional<std::size_t> next0, next1, nextLine;
                    if (flags & 2) next0 = in.Bits(fillBits);
                    if (flags & 4) next1 = in.Bits(fillBits);
                    if (flags & 8) nextLine = in.Bits(lineBits);
                    if (flags & 16) {
                        shape.layers.push_back(std::move(layer));
                        in.Align();
                        layer = ReadStyles(in, version);
                        fillBits = in.Bits(4), lineBits = in.Bits(4);
                        fill0 = fill1 = line = 0;
                    }
                    fill0 = next0.value_or(fill0), fill1 = next1.value_or(fill1), line = nextLine.value_or(line);
                    continue;
                }
                const bool straight = in.Bits(1);
                const auto bits = in.Bits(4) + 2;
                Edge e;
                e.from = pen;
                if (straight) {
                    e.to = pen;
                    const bool general = in.Bits(1);
                    const bool vertical = !general && in.Bits(1);
                    if (!vertical) e.to.x += in.Signed(bits);
                    if (general || vertical) e.to.y += in.Signed(bits);
                } else {
                    e.curve = true;
                    e.control.x = pen.x + in.Signed(bits);
                    e.control.y = pen.y + in.Signed(bits);
                    e.to.x = e.control.x + in.Signed(bits);
                    e.to.y = e.control.y + in.Signed(bits);
                }
                add(e);
            }
            shape.layers.push_back(std::move(layer));
            movie_.shapes_.insert_or_assign(id, std::move(shape));
        }

        Movie& movie_;
        std::size_t edges_ = 0, placements_ = 0;
    };

    namespace {
        using Draw = std::function<void(const Shape&, const Matrix&, const ColorTransform&)>;

        // Premultiplied floats.
        struct Canvas {
            int width, height;
            std::vector<Color> pixels;
            Canvas(int w, int h) : width(w), height(h), pixels(static_cast<std::size_t>(w) * h) {}
        };

        void Over(Color& under, const Color& c) {
            const float keep = 1 - c.a;
            under = {c.r + under.r * keep, c.g + under.g * keep, c.b + under.b * keep, c.a + under.a * keep};
        }

        // Signed-area coverage: each edge adds the area to its right, so a row's running sum is the winding there.
        class Coverage {
        public:
            Coverage(int w, int h) : width_(w), height_(h), cells_(static_cast<std::size_t>(w + 2) * h), top_(h) {}

            void Line(Point p0, Point p1) {
                // Written so that a NaN fails it.
                const auto onMap = [](float v) { return std::abs(v) < 1e6F; };
                if (!onMap(p0.x) || !onMap(p0.y) || !onMap(p1.x) || !onMap(p1.y) || p0.y == p1.y) return;
                float sign = 1;
                if (p0.y > p1.y) std::swap(p0, p1), sign = -1;
                const float slope = (p1.x - p0.x) / (p1.y - p0.y);
                if (!std::isfinite(slope)) return;
                const float begin = std::max(p0.y, 0.0F), end = std::min(p1.y, static_cast<float>(height_));
                if (begin >= end) return;
                const int first = static_cast<int>(begin), last = std::min(height_ - 1, static_cast<int>(end));
                top_ = std::min(top_, first), bottom_ = std::max(bottom_, last + 1);
                for (int y = first; y <= last; ++y) {
                    const float y0 = std::max(begin, static_cast<float>(y)), y1 = std::min(end, static_cast<float>(y + 1));
                    if (y1 <= y0) continue;
                    const auto x = [&](float at) { return std::clamp(p0.x + (at - p0.y) * slope, 0.0F, static_cast<float>(width_)); };
                    Span(y, x(y0), x(y1), (y1 - y0) * sign);
                }
            }

            [[nodiscard]] std::size_t Cells() const { return top_ < bottom_ ? static_cast<std::size_t>(bottom_ - top_) * width_ : 0; }

            void Fill(Canvas& out, const Color& color) {
                for (int y = top_; y < bottom_; ++y) {
                    auto* row = &cells_[static_cast<std::size_t>(y) * (width_ + 2)];
                    float sum = 0;
                    for (int x = 0; x < width_; ++x) {
                        sum += row[x];
                        const float a = std::min(std::abs(sum), 1.0F) * color.a;
                        if (a > 0.002F) Over(out.pixels[static_cast<std::size_t>(y) * width_ + x], {color.r * a, color.g * a, color.b * a, a});
                    }
                    std::fill(row, row + width_ + 2, 0.0F);
                }
                top_ = height_, bottom_ = 0;
            }

        private:
            void Span(int y, float x0, float x1, float area) {
                if (x0 > x1) std::swap(x0, x1);
                auto* row = &cells_[static_cast<std::size_t>(y) * (width_ + 2)];
                const int first = static_cast<int>(x0), last = static_cast<int>(x1);
                if (first == last) {
                    const float mean = (x0 + x1) / 2 - static_cast<float>(first);
                    row[first] += area * (1 - mean);
                    row[first + 1] += area * mean;
                    return;
                }
                const float perX = area / (x1 - x0);
                for (int x = first; x <= last; ++x) {
                    const float a = std::max(x0, static_cast<float>(x)), b = std::min(x1, static_cast<float>(x + 1));
                    if (b <= a) continue;
                    const float part = perX * (b - a), mean = (a + b) / 2 - static_cast<float>(x);
                    row[x] += part * (1 - mean);
                    row[x + 1] += part * mean;
                }
            }

            int width_, height_;
            std::vector<float> cells_;
            int top_, bottom_ = 0;
        };

        Matrix Fit(const Rect& art, int width, int height) {
            const float w = art.x1 - art.x0, h = art.y1 - art.y0;
            const float scale = std::min(static_cast<float>(width) / w, static_cast<float>(height) / h);
            return {scale, 0, 0, scale, (static_cast<float>(width) - w * scale) / 2 - art.x0 * scale,
                    (static_cast<float>(height) - h * scale) / 2 - art.y0 * scale};
        }

        template <class Line>
        void Flatten(const Edge& e, const Matrix& m, Line&& line) {
            const Point p0 = m(e.from), p2 = m(e.to);
            if (!e.curve) return line(p0, p2);
            const Point p1 = m(e.control);
            const float bend = std::hypot(p0.x - 2 * p1.x + p2.x, p0.y - 2 * p1.y + p2.y);
            const int steps = std::isfinite(bend) ? static_cast<int>(std::clamp(std::ceil(std::sqrt(bend * 1.5F)), 1.0F, 16.0F)) : 1;
            Point previous = p0;
            for (int i = 1; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps), u = 1 - t;
                const Point next{u * u * p0.x + 2 * u * t * p1.x + t * t * p2.x, u * u * p0.y + 2 * u * t * p1.y + t * t * p2.y};
                line(previous, next);
                previous = next;
            }
        }

        void Stroke(Coverage& coverage, Point a, Point b, float radius) {
            const float dx = b.x - a.x, dy = b.y - a.y, length = std::hypot(dx, dy);
            if (!(length > 0)) return;
            const float nx = -dy / length * radius, ny = dx / length * radius;
            const Point quad[]{{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
            for (int i = 0; i < 4; ++i) coverage.Line(quad[i], quad[(i + 1) % 4]);
            if (radius < 0.75F) return;
            // Round ends, wound as the quad is so they only add to it.
            constexpr int kSides = 10;
            const auto corner = [&](int i) {
                const float angle = -6.2831853F * static_cast<float>(i) / kSides;
                return Point{b.x + std::cos(angle) * radius, b.y + std::sin(angle) * radius};
            };
            for (int i = 0; i < kSides; ++i) coverage.Line(corner(i), corner(i + 1));
        }
    }

    // Walks the display tree at a tick.
    class Painter {
    public:
        explicit Painter(const Movie& movie) : movie_(movie) {}

        void Measure(std::uint32_t tick, std::optional<Rect>& out) {
            draws_ = 0;
            Visit(0, tick, {}, {}, 0, [&](const Shape& shape, const Matrix& m, const ColorTransform& t) {
                if (t.mul.a <= 0 && t.add.a <= 0) return;
                const auto& b = shape.bounds;
                for (const Point p : {Point{b.x0, b.y0}, {b.x1, b.y0}, {b.x0, b.y1}, {b.x1, b.y1}}) Extend(out, m(p));
            }, nullptr);
        }

        void Paint(std::uint32_t tick, const Matrix& view, Canvas& canvas) {
            Coverage coverage(canvas.width, canvas.height);
            Canvas* target = &canvas;
            draws_ = 0, work_ = 0;
            Visit(0, tick, view, {}, 0, [&](const Shape& shape, const Matrix& m, const ColorTransform& t) {
                const float scale = std::sqrt(std::abs(m.a * m.d - m.b * m.c));
                for (const auto& layer : shape.layers) {
                    for (const auto& fill : layer.fills) {
                        const auto color = Ink(t, fill.color);
                        if (color.a <= 0 || !Spend(fill.edges.size() * 16)) continue;
                        for (const auto& edge : fill.edges) Flatten(edge, m, [&](Point a, Point b) { coverage.Line(a, b); });
                        Spend(coverage.Cells());
                        coverage.Fill(*target, color);
                    }
                    for (const auto& stroke : layer.strokes) {
                        const auto color = Ink(t, stroke.color);
                        if (color.a <= 0 || !Spend(stroke.edges.size() * 64)) continue;
                        const float radius = std::max(stroke.width * scale, 1.0F) / 2;
                        for (const auto& edge : stroke.edges) Flatten(edge, m, [&](Point a, Point b) { Stroke(coverage, a, b, radius); });
                        Spend(coverage.Cells());
                        coverage.Fill(*target, color);
                    }
                }
            }, &target);
        }

        [[nodiscard]] bool Exhausted() const { return work_ > kMaxWork; }

    private:
        bool Spend(std::size_t work) { return (work_ += work) <= kMaxWork; }

        // A mask's shape is what counts, not its colour.
        [[nodiscard]] Color Ink(const ColorTransform& t, const Color& color) const {
            return masking_ ? Color{1, 1, 1, 1} : color.a > 0 ? Apply(t, color) : Color{};
        }

        // `target`, when painting, is swapped while a mask and what it covers are drawn apart.
        void Visit(std::uint16_t id, std::uint32_t tick, const Matrix& matrix, const ColorTransform& color, int nesting, const Draw& draw,
                   Canvas** target) {
            const auto sprite = movie_.sprites_.find(id);
            if (sprite == movie_.sprites_.end() || sprite->second.frames.empty() || nesting > kMaxNesting) return;
            const auto& frames = sprite->second.frames;
            const auto frame = static_cast<std::uint32_t>(tick % frames.size());
            const auto& list = frames[frame];

            const auto one = [&](std::uint16_t depth, const Placement& p) {
                if (++draws_ > kMaxDraws) return;
                const auto m = matrix * p.matrix;
                const auto t = color * p.color;
                if (const auto shape = movie_.shapes_.find(p.character); shape != movie_.shapes_.end()) return draw(shape->second, m, t);
                // A child there for the whole loop plays on when its parent loops; any other starts again with it.
                const auto last = frames.back().find(depth);
                const bool stays = p.born == 0 && last != frames.back().end() && last->second.born == 0 && last->second.character == p.character;
                if (p.character) Visit(p.character, stays ? tick : frame - static_cast<std::uint32_t>(p.born), m, t, nesting + 1, draw, target);
            };

            const auto range = [&](const auto& self, DisplayList::const_iterator it, DisplayList::const_iterator stop) -> void {
                while (it != stop) {
                    const auto& [depth, p] = *it;
                    // Inside a mask, or past the budget, nothing is masked again.
                    if (!p.clipDepth || (target && (masking_ || !Spend((*target)->pixels.size() * 4)))) {
                        one(depth, p);
                        ++it;
                        continue;
                    }
                    // An inner mask cannot reach past the outer one's layers.
                    auto end = std::next(it);
                    while (end != stop && end->first <= p.clipDepth) ++end;
                    if (!target) {   // measuring: the mask bounds what it covers closely enough
                        one(depth, p);
                        it = end;
                        continue;
                    }
                    Canvas* under = *target;
                    Canvas mask(under->width, under->height), covered(under->width, under->height);
                    *target = &mask;
                    masking_ = true;
                    one(depth, p);
                    masking_ = false;
                    *target = &covered;
                    self(self, std::next(it), end);
                    it = end;
                    *target = under;
                    for (std::size_t i = 0; i < under->pixels.size(); ++i) {
                        const float a = mask.pixels[i].a;
                        const auto& c = covered.pixels[i];
                        if (a > 0 && c.a > 0) Over(under->pixels[i], {c.r * a, c.g * a, c.b * a, c.a * a});
                    }
                }
            };
            range(range, list.begin(), list.end());
        }

        const Movie& movie_;
        int draws_ = 0;
        std::size_t work_ = 0;
        bool masking_ = false;
    };

    std::shared_ptr<const Movie> Movie::Load(std::span<const std::byte> file) {
        try {
            Reader head{file};
            const auto signature = head.U8();
            if ((signature != 'F' && signature != 'C') || head.U8() != 'W' || head.U8() != 'S') return nullptr;
            head.U8();
            const auto length = head.U32();
            if (length < 8) return nullptr;
            std::vector<std::byte> unpacked;
            auto body = file.subspan(8);
            if (signature == 'C') {
                unpacked = Inflate(body, length - 8);
                body = unpacked;
            }
            auto movie = std::make_shared<Movie>();
            Reader in{body};
            movie->stage_ = in.ReadRect();
            movie->fps_ = std::clamp(static_cast<float>(in.U16()) / 256, 1.0F, 60.0F);
            in.U16();
            Parser(*movie).Timeline(in, 0, 0);
            movie->bounds_ = movie->Measure();
            const auto& b = movie->bounds_;
            // Written so that a NaN fails it.
            if (!(b.x1 - b.x0 >= 20 && b.y1 - b.y0 >= 20)) return nullptr;
            Canvas trial(360, 360);
            Painter painter(*movie);
            for (const std::uint32_t tick : {0u, 30u, 90u}) {
                painter.Paint(tick, Fit(b, trial.width, trial.height), trial);
                if (painter.Exhausted()) return nullptr;
            }
            movie->colored_ = movie->LooksColored();
            return movie;
        } catch (const std::exception&) {
            return nullptr;
        }
    }

    Rect Movie::Measure() const {
        std::size_t longest = 1;
        for (const auto& [id, sprite] : sprites_) longest = std::max(longest, sprite.frames.size());
        std::optional<Rect> art;
        Painter painter(*this);
        for (std::uint32_t tick = 0; tick < std::min<std::size_t>(longest, kMeasuredTicks); ++tick) painter.Measure(tick, art);
        const auto all = art.value_or(Rect{});
        // Art waits off the stage for its turn.
        return {std::max(all.x0, stage_.x0), std::max(all.y0, stage_.y0), std::min(all.x1, stage_.x1), std::min(all.y1, stage_.y1)};
    }

    bool Movie::LooksColored() const {
        int seen = 0, colored = 0;
        for (const std::uint32_t tick : {0u, 30u, 90u}) {
            const auto image = Render(tick, 64, 64);
            for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
                const auto* p = &image.rgba[i];
                if (p[3] < 128) continue;
                ++seen;
                if (std::max({p[0], p[1], p[2]}) - std::min({p[0], p[1], p[2]}) > 30) ++colored;
            }
        }
        // Stray tints in line art are not colour.
        return colored * 20 > seen;
    }

    Image Movie::Render(std::uint32_t tick, int width, int height) const {
        Image image{width, height, std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        Canvas canvas(width, height);
        Painter(*this).Paint(tick, Fit(bounds_, width, height), canvas);
        const auto byte = [](float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0F, 1.0F) * 255 + 0.5F); };
        for (std::size_t i = 0; i < canvas.pixels.size(); ++i) {
            const auto& c = canvas.pixels[i];
            if (c.a <= 0) continue;
            auto* out = &image.rgba[i * 4];
            out[0] = byte(c.r / c.a), out[1] = byte(c.g / c.a), out[2] = byte(c.b / c.a), out[3] = byte(c.a);
        }
        return image;
    }
}
