#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fo76mm::travel_cost {
    inline int Price(double distance, bool differentRegion, bool travelAgent, double multiplier = 1.0) {
        const double base = differentRegion ? 150.0 : !std::isfinite(distance) ? 60.0 :
            std::clamp(std::ceil(std::max(0.0, distance) / 10000.0), 1.0, 60.0);
        const int caps = static_cast<int>(std::ceil(base * multiplier));
        return travelAgent ? (caps * 70 + 99) / 100 : caps;
    }

    class Confirmation {
    public:
        std::uint32_t Offer(std::uint64_t destination, int cost) {
            destination_ = destination;
            cost_ = cost;
            token_ = ++sequence_;
            if (!token_) token_ = ++sequence_;
            return token_;
        }
        bool Consume(std::uint32_t token, std::uint64_t destination, int cost) {
            const bool valid = token && token == token_ && destination == destination_ && cost == cost_;
            Clear();
            return valid;
        }
        void Clear() { token_ = 0; }
    private:
        std::uint32_t sequence_{}, token_{};
        std::uint64_t destination_{};
        int cost_{};
    };

    class Payment {
    public:
        std::uintptr_t Start(int cost) {
            cost_ = cost;
            token_ = ++sequence_;
            if (!token_) token_ = ++sequence_;
            return token_;
        }
        bool Matches(std::uintptr_t token) const { return token && token == token_; }
        int Finish(std::uintptr_t token, bool arrived) {
            if (!Matches(token)) return 0;
            const int amount = arrived ? cost_ : 0;
            Clear();
            return amount;
        }
        void Clear() { token_ = 0; cost_ = 0; }
    private:
        std::uintptr_t sequence_{}, token_{};
        int cost_{};
    };
}
