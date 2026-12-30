#include "map/TerrainSource.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <zlib.h>

namespace fo76mm::topo {
    namespace {
        constexpr int kMaxSide = 2049;
        constexpr std::size_t kMaxRecord = 16 * 1024 * 1024;
        using Bytes = std::vector<std::uint8_t>;
        using Key = std::pair<std::string, std::uint32_t>;
        template<class T> T Value(std::span<const std::uint8_t> bytes, std::size_t at = 0) {
            if (at + sizeof(T) > bytes.size()) throw std::runtime_error("Truncated terrain record");
            T value;
            std::memcpy(&value, bytes.data() + at, sizeof(T));
            return value;
        }
        std::string Lower(std::string text) {
            for (auto& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            return text;
        }
        std::string Text(std::span<const std::uint8_t> bytes) {
            const auto end = std::find(bytes.begin(), bytes.end(), 0);
            return {bytes.begin(), end};
        }
        constexpr std::uint32_t Tag(const char* s) {
            return static_cast<std::uint32_t>(s[0]) | (s[1] << 8) | (s[2] << 16) | (s[3] << 24);
        }
        template<class F> void Fields(std::span<const std::uint8_t> bytes, F&& visit) {
            std::size_t at = 0;
            std::uint32_t extended = 0;
            while (at < bytes.size()) {
                const auto tag = Value<std::uint32_t>(bytes, at);
                const auto fieldSize = Value<std::uint16_t>(bytes, at + 4);
                at += 6;
                if (tag == Tag("XXXX")) {
                    if (fieldSize != 4) throw std::runtime_error("Invalid extended terrain field");
                    extended = Value<std::uint32_t>(bytes, at);
                    at += 4;
                    continue;
                }
                const std::size_t size = extended ? extended : fieldSize;
                extended = 0;
                if (size > bytes.size() - at) throw std::runtime_error("Truncated terrain field");
                visit(tag, bytes.subspan(at, size));
                at += size;
            }
            if (extended) throw std::runtime_error("Incomplete extended terrain field");
        }
        struct Cell {
            int x = 0, y = 0;
            bool exterior = false, water = false, deleted = false;
            float waterHeight = std::numeric_limits<float>::max();
            std::size_t order = 0;
            std::optional<std::array<float, 1089>> heights;
        };
        struct Source {
            std::map<Key, Cell> cells;
            float land = 0, water = 0;
            bool found = false;
            std::size_t order = 0;
        };
        class Reader {
        public:
            Reader(const std::filesystem::path& path, const Request& request, Source& source, std::stop_token stop) :
                file_(path, std::ios::binary | std::ios::ate), own_(Lower(path.filename().string())),
                target_{Lower(request.plugin), request.object}, source_(source), stop_(stop) {
                if (!file_) throw std::runtime_error("Cannot read loaded plugin: " + path.filename().string());
                const auto size = file_.tellg();
                if (size < 24) throw std::runtime_error("Incomplete plugin header: " + path.filename().string());
                end_ = static_cast<std::uint64_t>(size);
            }
            void Run() {
                const auto header = Read(0, 24);
                if (Value<std::uint32_t>(header) != Tag("TES4")) throw std::runtime_error("Invalid plugin header");
                const auto size = Value<std::uint32_t>(header, 4);
                const auto body = Body(24, size, Value<std::uint32_t>(header, 8));
                Fields(body, [&](auto tag, auto bytes) { if (tag == Tag("MAST")) masters_.push_back(Lower(Text(bytes))); });
                masters_.push_back(own_);
                if (std::find(masters_.begin(), masters_.end(), target_.first) == masters_.end()) return;
                Walk(24ULL + size, end_, false, {}, 0);
            }
        private:
            Bytes Read(std::uint64_t at, std::size_t size) {
                if (size > kMaxRecord || at > end_ || size > end_ - at) throw std::runtime_error("Invalid terrain record size");
                Bytes bytes(size);
                file_.seekg(static_cast<std::streamoff>(at));
                file_.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size));
                if (!file_) throw std::runtime_error("Cannot read terrain record");
                return bytes;
            }
            Bytes Body(std::uint64_t at, std::uint32_t size, std::uint32_t flags) {
                auto bytes = Read(at, size);
                if (!(flags & 0x40000)) return bytes;
                const auto unpacked = Value<std::uint32_t>(bytes);
                if (unpacked > kMaxRecord) throw std::runtime_error("Terrain record exceeds decompression limit");
                Bytes output(unpacked);
                uLongf length = unpacked;
                if (uncompress(output.data(), &length, bytes.data() + 4, static_cast<uLong>(bytes.size() - 4)) != Z_OK || length != unpacked)
                    throw std::runtime_error("Invalid compressed terrain record");
                return output;
            }
            Key Resolve(std::uint32_t id) const {
                const auto index = id >> 24;
                if (index >= masters_.size()) throw std::runtime_error("Invalid terrain master index");
                return {masters_[index], id & 0xFFFFFF};
            }
            void Walk(std::uint64_t at, std::uint64_t end, bool inWorld, Key cell, int depth) {
                if (depth > 16) throw std::runtime_error("Invalid terrain group nesting");
                while (at < end && !stop_.stop_requested()) {
                    if (end - at < 24) throw std::runtime_error("Truncated terrain group");
                    const auto h = Read(at, 24);
                    const auto tag = Value<std::uint32_t>(h), size = Value<std::uint32_t>(h, 4);
                    const bool group = tag == Tag("GRUP");
                    const std::uint64_t next = at + (group ? size : 24ULL + size);
                    if (next > end || next < at + 24) throw std::runtime_error("Invalid terrain group size");
                    if (group) {
                        const auto label = Value<std::uint32_t>(h, 8), kind = Value<std::uint32_t>(h, 12);
                        if (kind == 0 && label == Tag("WRLD")) Walk(at + 24, next, false, {}, depth + 1);
                        else if (kind == 1 && Resolve(label) == target_) Walk(at + 24, next, true, {}, depth + 1);
                        else if (inWorld && kind != 0 && kind != 1)
                            Walk(at + 24, next, true, kind == 6 ? Resolve(label) : cell, depth + 1);
                    } else {
                        const auto flags = Value<std::uint32_t>(h, 8);
                        if (!(flags & 0x1000)) {
                            if (tag == Tag("WRLD") && Resolve(Value<std::uint32_t>(h, 12)) == target_)
                                World(Body(at + 24, size, flags));
                            else if (inWorld && tag == Tag("CELL"))
                                CellRecord(Resolve(Value<std::uint32_t>(h, 12)), Body(at + 24, size, flags), flags);
                            else if (inWorld && tag == Tag("LAND") && !cell.first.empty())
                                Land(cell, Body(at + 24, size, flags), flags);
                        }
                    }
                    at = next;
                }
            }
            void World(const Bytes& bytes) {
                Fields(bytes, [&](auto tag, auto data) {
                    if (tag == Tag("DNAM")) {
                        source_.land = Value<float>(data);
                        source_.water = Value<float>(data, 4);
                        source_.found = true;
                    }
                });
            }
            void CellRecord(const Key& key, const Bytes& bytes, std::uint32_t flags) {
                auto& c = source_.cells[key];
                c.order = ++source_.order;
                c.exterior = false;
                c.water = false;
                c.deleted = (flags & 0x20) != 0;
                c.waterHeight = std::numeric_limits<float>::max();
                Fields(bytes, [&](auto tag, auto data) {
                    if (tag == Tag("XCLC")) { c.x = Value<std::int32_t>(data); c.y = Value<std::int32_t>(data, 4); c.exterior = true; }
                    else if (tag == Tag("DATA")) c.water = (Value<std::uint8_t>(data) & 2) != 0;
                    else if (tag == Tag("XCLW")) c.waterHeight = Value<float>(data);
                });
            }
            void Land(const Key& key, const Bytes& bytes, std::uint32_t flags) {
                auto& c = source_.cells[key];
                c.order = ++source_.order;
                c.heights.reset();
                if (flags & 0x20) return;
                Fields(bytes, [&](auto tag, auto data) {
                    if (tag != Tag("VHGT")) return;
                    if (data.size() != 1096) throw std::runtime_error("Invalid LAND height grid");
                    c.heights.emplace();
                    float first = Value<float>(data);
                    for (int y = 0; y < 33; ++y) {
                        first += Value<std::int8_t>(data, 4 + y * 33);
                        float value = first;
                        for (int x = 0; x < 33; ++x) {
                            if (x) value += Value<std::int8_t>(data, 4 + y * 33 + x);
                            const float height = value * 8;
                            if (!std::isfinite(height)) throw std::runtime_error("Invalid terrain height");
                            (*c.heights)[y * 33 + x] = height;
                        }
                    }
                });
            }
            std::ifstream file_;
            std::uint64_t end_ = 0;
            std::string own_;
            Key target_;
            Source& source_;
            std::stop_token stop_;
            std::vector<std::string> masters_;
        };

        Raster Rasterize(Source& source, const Request& request, std::stop_token stop) {
            Raster result;
            std::map<std::pair<int, int>, const Cell*> cells;
            const auto& b = request.bounds;
            for (const auto& [_, c] : source.cells) {
                if (!c.exterior || c.deleted || !c.heights) continue;
                if ((static_cast<double>(c.x) + 1) * 4096 < b.left || static_cast<double>(c.x) * 4096 > b.right ||
                    (static_cast<double>(c.y) + 1) * 4096 < b.bottom || static_cast<double>(c.y) * 4096 > b.top) continue;
                auto& selected = cells[{c.x, c.y}];
                if (!selected || selected->order < c.order) selected = &c;
            }
            if (cells.empty()) throw std::runtime_error("No landscape terrain is available for this map");
            int minX = cells.begin()->first.first, maxX = minX, minY = cells.begin()->first.second, maxY = minY;
            for (const auto& [xy, _] : cells) {
                minX = std::min(minX, xy.first); maxX = std::max(maxX, xy.first);
                minY = std::min(minY, xy.second); maxY = std::max(maxY, xy.second);
            }
            const auto spanX = static_cast<std::int64_t>(maxX) - minX + 1, spanY = static_cast<std::int64_t>(maxY) - minY + 1;
            int stride = 1;
            const int limit = request.overview ? 513 : kMaxSide;
            while (std::max(spanX, spanY) * 32 / stride >= limit && stride <= 32) stride *= 2;
            if (stride > 32) throw std::runtime_error("This world exceeds the terrain sampling limit");
            const int samples = 32 / stride;
            auto& t = result.terrain;
            t.width = static_cast<int>(spanX * samples + 1); t.height = static_cast<int>(spanY * samples + 1);
            t.step = 128.0F * stride;
            t.bounds = {minX * 4096.0, (maxY + 1.0) * 4096, (maxX + 1.0) * 4096, minY * 4096.0};
            t.waterLevel = source.water;
            t.minHeight = std::numeric_limits<float>::max(); t.maxHeight = -t.minHeight;
            const auto count = static_cast<std::size_t>(t.width) * t.height;
            std::vector<float> heights(count, source.land);
            result.rgba.resize(count * 4);
            for (const auto& [_, c] : cells) {
                if (stop.stop_requested()) return {};
                const int col = (c->x - minX) * samples, row = (maxY - c->y) * samples;
                // Some converted Skyrim cells store a negative water plane as an unsigned 32-bit height.
                const float water = std::abs(c->waterHeight) < 0x1p31F ? c->waterHeight : source.water;
                for (int y = 0; y <= samples; ++y) for (int x = 0; x <= samples; ++x) {
                    const auto index = static_cast<std::size_t>(row + y) * t.width + col + x;
                    const auto height = (*c->heights)[(32 - y * stride) * 33 + x * stride];
                    heights[index] = height;
                    result.rgba[index * 4 + 2] = c->water && height < water ? 255 : 0;
                    result.rgba[index * 4 + 3] = 255;
                }
            }
            for (std::size_t i = 0; i < count; ++i) if (result.rgba[i * 4 + 3]) {
                t.minHeight = std::min(t.minHeight, heights[i]); t.maxHeight = std::max(t.maxHeight, heights[i]);
            }
            const double range = std::max(static_cast<double>(t.maxHeight) - t.minHeight, 1.0);
            // On the Regions overview, empty cells around islands use the world's submerged default ground.
            const bool ocean = request.overview && source.land < source.water;
            for (std::size_t i = 0; i < count; ++i) {
                if ((i & 0xFFFF) == 0 && stop.stop_requested()) return {};
                if (ocean && !result.rgba[i * 4 + 3]) {
                    result.rgba[i * 4 + 2] = 255;
                    result.rgba[i * 4 + 3] = 255;
                }
                const double normalized = std::clamp((static_cast<double>(heights[i]) - t.minHeight) / range, 0.0, 1.0);
                const auto packed = static_cast<unsigned>(std::lround(normalized * 65535));
                result.rgba[i * 4] = static_cast<std::uint8_t>(packed >> 8);
                result.rgba[i * 4 + 1] = static_cast<std::uint8_t>(packed & 255);
            }
            t.interval = std::clamp(std::exp2(std::round(std::log2(std::max(t.maxHeight - t.waterLevel, 1.0F) / 8))), 32.0F, 256.0F);
            result.tiles = cells.size();
            return result;
        }
    }

    std::optional<double> SampleHeight(const Raster& raster, double wx, double wy) {
        const auto& t = raster.terrain;
        if (t.width < 2 || t.height < 2 || t.step <= 0 || raster.rgba.size() < static_cast<std::size_t>(t.width) * t.height * 4)
            return std::nullopt;
        const double col = (wx - t.bounds.left) / t.step, row = (t.bounds.top - wy) / t.step;
        if (!(col >= 0 && row >= 0 && col <= t.width - 1 && row <= t.height - 1)) return std::nullopt;
        const int c0 = std::min(static_cast<int>(col), t.width - 2), r0 = std::min(static_cast<int>(row), t.height - 2);
        const auto at = [&](int c, int r) {
            const auto* sample = &raster.rgba[(static_cast<std::size_t>(r) * t.width + c) * 4];
            const double height = t.minHeight + (sample[0] * 256 + sample[1]) / 65535.0 * (static_cast<double>(t.maxHeight) - t.minHeight);
            return sample[2] ? std::max(height, static_cast<double>(t.waterLevel)) : height;
        };
        const double fx = col - c0, fy = row - r0;
        return std::lerp(std::lerp(at(c0, r0), at(c0 + 1, r0), fx), std::lerp(at(c0, r0 + 1), at(c0 + 1, r0 + 1), fx), fy);
    }

    bool Request::operator==(const Request& b) const {
        return world == b.world && plugin == b.plugin && object == b.object && bounds.left == b.bounds.left &&
               bounds.top == b.bounds.top && bounds.right == b.bounds.right && bounds.bottom == b.bounds.bottom && overview == b.overview;
    }
    Raster ReadTerrain(const std::vector<std::filesystem::path>& plugins, const Request& request,
                       std::stop_token stop, std::atomic<int>* progress) {
        try {
            if (!request.bounds.Valid() || request.plugin.empty()) throw std::runtime_error("Map terrain coordinates are unavailable");
            Source source;
            std::vector<std::string> skipped;
            for (std::size_t i = 0; i < plugins.size(); ++i) {
                if (stop.stop_requested()) return {};
                try {
                    Reader(plugins[i], request, source, stop).Run();
                } catch (const std::exception& error) {
                    // One damaged plugin costs its own changes, not the map; only the world's own plugin is required.
                    const auto utf8 = plugins[i].filename().u8string();
                    const std::string name(reinterpret_cast<const char*>(utf8.data()), utf8.size());
                    skipped.push_back(name + " (" + error.what() + ")");
                    if (Lower(name) == Lower(request.plugin)) throw std::runtime_error(skipped.back());
                }
                if (progress) *progress = static_cast<int>((i + 1) * 90 / plugins.size());
            }
            if (stop.stop_requested()) return {};
            if (!source.found || !std::isfinite(source.water) || !std::isfinite(source.land))
                throw std::runtime_error("Worldspace terrain data is unavailable");
            auto result = Rasterize(source, request, stop);
            result.skipped = std::move(skipped);
            if (progress) *progress = 100;
            return result;
        } catch (const std::exception& error) {
            Raster result;
            result.error = error.what();
            return result;
        }
    }
}
