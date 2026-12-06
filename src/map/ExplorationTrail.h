#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <vector>

namespace fo76mm::trail {
    inline constexpr std::size_t MaxPoints = 2'000'000;
    inline constexpr std::size_t MaxWorlds = 1024;
    inline constexpr std::size_t MaxBytes = 8 * 1024 * 1024;

    struct Point {
        float x = 0, y = 0;
        bool start = false;
        std::uint64_t timestamp = 0;
        std::uint32_t session = 0;
    };

    class History {
    public:
        void Observe(std::uint32_t world, std::uint32_t sourceWorld, float x, float y, double seconds, double interval,
                     std::uint64_t timestamp = 0);
        void BeginSession();
        void Break();
        void Clear();
        void ClearWorld(std::uint32_t world);
        const std::vector<Point>& Points(std::uint32_t world) const;
        std::size_t Count() const { return count_; }
        std::uint64_t Revision() const { return revision_; }
        bool Full() const { return full_; }
        std::uint32_t CurrentSession() const { return session_; }
        std::size_t StoredBytes() const { return bytes_; }
        std::vector<std::uint8_t> Encode() const;
        bool Decode(std::span<const std::uint8_t> bytes,
                    const std::function<std::optional<std::uint32_t>(std::uint32_t)>& resolve);
    private:
        struct Observation {
            std::uint32_t world, sourceWorld;
            float x, y;
            double seconds;
            std::uint64_t timestamp;
        };
        void Append(const Observation& point, bool start);
        std::map<std::uint32_t, std::vector<Point>> worlds_;
        std::optional<Observation> last_;
        double storedAt_ = 0;
        std::size_t count_ = 0;
        std::uint64_t revision_ = 0;
        std::uint32_t session_ = 0;
        std::size_t bytes_ = 9;
        bool full_ = false;
    };
}
