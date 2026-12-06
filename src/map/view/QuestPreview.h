#pragma once

#include <optional>
#include <string>

namespace fo76mm::view {
    class QuestPreviewTimer {
    public:
        static constexpr double kShowDelayMs = 180, kHideDelayMs = 250;

        void Hover(std::string id, double nowMs);
        void Leave(double nowMs);
        void Keep();
        void Pin();
        void Cancel();
        std::optional<std::string> Visible(double nowMs) const;
        bool Pinned() const { return pinned_; }

    private:
        void Promote(double nowMs);

        std::optional<std::string> shown_, pending_;
        double showAt_ = 0;
        std::optional<double> hideAt_;
        bool pinned_ = false;
    };
}
