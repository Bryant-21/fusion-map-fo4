#include "map/view/QuestPreview.h"

namespace fo76mm::view {
    void QuestPreviewTimer::Promote(double nowMs) {
        if (pending_ && nowMs >= showAt_) shown_ = std::exchange(pending_, std::nullopt);
        if (hideAt_ && nowMs >= *hideAt_) Cancel();
    }

    void QuestPreviewTimer::Hover(std::string id, double nowMs) {
        Promote(nowMs);
        hideAt_.reset();
        if (shown_ == id) {
            pending_.reset();
            return;
        }
        pending_ = std::move(id);
        showAt_ = nowMs + kShowDelayMs;
    }

    void QuestPreviewTimer::Leave(double nowMs) {
        Promote(nowMs);
        pending_.reset();
        if (shown_ && !pinned_) hideAt_ = nowMs + kHideDelayMs;
    }

    void QuestPreviewTimer::Keep() {
        pending_.reset();
        hideAt_.reset();
    }

    void QuestPreviewTimer::Pin() {
        if (!shown_) shown_ = std::exchange(pending_, std::nullopt);
        pending_.reset();
        hideAt_.reset();
        pinned_ = shown_.has_value();
    }

    void QuestPreviewTimer::Cancel() {
        shown_.reset();
        pending_.reset();
        hideAt_.reset();
        pinned_ = false;
    }

    std::optional<std::string> QuestPreviewTimer::Visible(double nowMs) const {
        if (pinned_) return shown_;
        if (hideAt_ && nowMs >= *hideAt_) return std::nullopt;
        if (pending_ && nowMs >= showAt_) return pending_;
        return shown_;
    }
}
