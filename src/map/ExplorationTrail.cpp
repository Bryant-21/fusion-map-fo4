#include "map/ExplorationTrail.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace fo76mm::trail {
    namespace {
        constexpr double kMinMovement = 64;

        template<class T> void Write(std::vector<std::uint8_t>& bytes, T value) {
            const auto* data = reinterpret_cast<const std::uint8_t*>(&value);
            bytes.insert(bytes.end(), data, data + sizeof(T));
        }

        template<class T> bool Read(std::span<const std::uint8_t>& bytes, T& value) {
            if (bytes.size() < sizeof(T)) return false;
            std::memcpy(&value, bytes.data(), sizeof(T));
            bytes = bytes.subspan(sizeof(T));
            return true;
        }

        void WriteDelta(std::vector<std::uint8_t>& bytes, std::int64_t delta) {
            std::uint64_t value = delta < 0 ? static_cast<std::uint64_t>(-(delta + 1)) * 2 + 1 : static_cast<std::uint64_t>(delta) * 2;
            while (value >= 128) { bytes.push_back(static_cast<std::uint8_t>(value | 128)); value >>= 7; }
            bytes.push_back(static_cast<std::uint8_t>(value));
        }

        bool ReadDelta(std::span<const std::uint8_t>& bytes, std::int64_t& delta) {
            std::uint64_t value = 0;
            for (int shift = 0; shift <= 63; shift += 7) {
                std::uint8_t byte = 0;
                if (!Read(bytes, byte) || (shift == 63 && byte > 1)) return false;
                value |= static_cast<std::uint64_t>(byte & 127) << shift;
                if (byte < 128) {
                    delta = value & 1 ? -static_cast<std::int64_t>(value >> 1) - 1 : static_cast<std::int64_t>(value >> 1);
                    return true;
                }
            }
            return false;
        }

        void WritePoint(std::vector<std::uint8_t>& bytes, const Point& point, const Point& previous) {
            const bool session = point.session != previous.session;
            bytes.push_back(static_cast<std::uint8_t>((point.start ? 1 : 0) | (session ? 2 : 0)));
            if (session) WriteDelta(bytes, point.session);
            WriteDelta(bytes, static_cast<std::int64_t>(point.x) - static_cast<std::int64_t>(previous.x));
            WriteDelta(bytes, static_cast<std::int64_t>(point.y) - static_cast<std::int64_t>(previous.y));
            WriteDelta(bytes, static_cast<std::int64_t>(point.timestamp) - static_cast<std::int64_t>(previous.timestamp));
        }
    }

    const std::vector<Point>& History::Points(std::uint32_t world) const {
        static const std::vector<Point> empty;
        const auto it = worlds_.find(world);
        return it == worlds_.end() ? empty : it->second;
    }

    void History::Append(const Observation& point, bool start) {
        if (full_) return;
        const bool newWorld = !worlds_.contains(point.world);
        if (count_ >= MaxPoints || (newWorld && worlds_.size() >= MaxWorlds)) { full_ = true; ++revision_; return; }
        const auto& old = Points(point.world);
        const Point previous = old.empty() ? Point{} : old.back();
        if (!start && !old.empty() && std::hypot(point.x - previous.x, point.y - previous.y) < kMinMovement) return;
        const Point next{std::round(point.x), std::round(point.y), start || old.empty(), point.timestamp, session_};
        std::vector<std::uint8_t> encoded;
        WritePoint(encoded, next, previous);
        const auto added = encoded.size() + (newWorld ? 8 : 0);
        if (added > MaxBytes - bytes_) { full_ = true; ++revision_; return; }
        auto& points = worlds_[point.world];
        points.push_back(next);
        bytes_ += added;
        storedAt_ = point.seconds;
        ++count_;
        ++revision_;
    }

    void History::Observe(std::uint32_t world, std::uint32_t sourceWorld, float x, float y, double seconds, double interval,
                           std::uint64_t timestamp) {
        if (!world || !sourceWorld || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(seconds) ||
            std::abs(static_cast<double>(x)) > 2'000'000'000 || std::abs(static_cast<double>(y)) > 2'000'000'000 ||
            timestamp > 32'503'680'000ULL || !std::isfinite(interval) || interval < 1 || interval > 60) {
            Break();
            return;
        }
        if (!session_) BeginSession();
        if (last_) {
            const double elapsed = seconds - last_->seconds;
            // Observe every second even at long save intervals, so a teleport cannot masquerade as a long walk.
            if (last_->world != world || last_->sourceWorld != sourceWorld || elapsed <= 0 || elapsed > 3 ||
                timestamp < last_->timestamp || std::hypot(x - last_->x, y - last_->y) > 256 + 1200 * elapsed) Break();
        }
        const Observation point{world, sourceWorld, x, y, seconds, timestamp};
        if (!last_ || seconds - storedAt_ >= interval) Append(point, !last_);
        last_ = point;
    }

    void History::Break() {
        if (last_) Append(*last_, false);
        last_.reset();
    }

    void History::BeginSession() {
        Break();
        if (session_ == UINT32_MAX) full_ = true;
        else ++session_;
        ++revision_;
    }

    void History::Clear() {
        worlds_.clear();
        last_.reset();
        count_ = 0;
        session_ = 0;
        bytes_ = 9;
        full_ = false;
        ++revision_;
    }

    void History::ClearWorld(std::uint32_t world) {
        if (last_ && last_->world == world) last_.reset();
        if (const auto it = worlds_.find(world); it != worlds_.end()) {
            count_ -= it->second.size();
            worlds_.erase(it);
            bytes_ = Encode().size();
            full_ = false;
            ++revision_;
        }
    }

    std::vector<std::uint8_t> History::Encode() const {
        std::vector<std::uint8_t> bytes;
        bytes.reserve(bytes_);
        Write(bytes, static_cast<std::uint32_t>(worlds_.size()));
        Write(bytes, session_);
        Write(bytes, static_cast<std::uint8_t>(full_));
        for (const auto& [world, points] : worlds_) {
            Write(bytes, world);
            Write(bytes, static_cast<std::uint32_t>(points.size()));
            Point previous;
            for (const auto& point : points) { WritePoint(bytes, point, previous); previous = point; }
        }
        return bytes;
    }

    bool History::Decode(std::span<const std::uint8_t> bytes,
                         const std::function<std::optional<std::uint32_t>(std::uint32_t)>& resolve) {
        const auto originalSize = bytes.size();
        std::uint32_t worlds = 0, session = 0;
        std::uint8_t full = 0;
        if (bytes.size() > MaxBytes || !Read(bytes, worlds) || worlds > MaxWorlds || !Read(bytes, session) ||
            !Read(bytes, full) || full > 1) return false;
        std::map<std::uint32_t, std::vector<Point>> restored;
        std::size_t readCount = 0, keptCount = 0;
        for (std::uint32_t w = 0; w < worlds; ++w) {
            std::uint32_t savedWorld = 0, count = 0;
            if (!Read(bytes, savedWorld) || !savedWorld || !Read(bytes, count) || count > MaxPoints - readCount ||
                count > bytes.size() / 4) return false;
            readCount += count;
            const auto world = resolve(savedWorld);
            std::vector<Point>* points = nullptr;
            if (world && *world) {
                if (restored.contains(*world)) return false;
                points = &restored[*world];
                points->reserve(count);
                keptCount += count;
            }
            Point previous;
            for (std::uint32_t p = 0; p < count; ++p) {
                Point point;
                std::uint8_t flags = 0;
                std::int64_t pointSession = previous.session, dx = 0, dy = 0, dt = 0;
                if (!Read(bytes, flags) || flags > 3 || ((flags & 2) && !ReadDelta(bytes, pointSession)) ||
                    !ReadDelta(bytes, dx) || !ReadDelta(bytes, dy) || !ReadDelta(bytes, dt) ||
                    dx < -4'000'000'000LL || dx > 4'000'000'000LL || dy < -4'000'000'000LL || dy > 4'000'000'000LL ||
                    dt < -32'503'680'000LL || dt > 32'503'680'000LL || pointSession <= 0 || pointSession > session ||
                    ((p == 0 || pointSession != previous.session) && !(flags & 1))) return false;
                const double x = previous.x + static_cast<double>(dx), y = previous.y + static_cast<double>(dy);
                const auto timestamp = static_cast<std::int64_t>(previous.timestamp) + dt;
                if (std::abs(x) > 2'000'000'000 || std::abs(y) > 2'000'000'000 || timestamp < 0 || timestamp > 32'503'680'000LL) return false;
                point = {static_cast<float>(x), static_cast<float>(y), (flags & 1) != 0,
                         static_cast<std::uint64_t>(timestamp), static_cast<std::uint32_t>(pointSession)};
                if (points) points->push_back(point);
                previous = point;
            }
        }
        if (!bytes.empty()) return false;
        worlds_ = std::move(restored);
        count_ = keptCount;
        session_ = session;
        full_ = full != 0;
        bytes_ = originalSize;
        if (keptCount != readCount) { bytes_ = Encode().size(); full_ = false; }
        last_.reset();
        ++revision_;
        return true;
    }
}
