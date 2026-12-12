#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <vector>

namespace fo76mm {
    // Add targets in increasing order.
    class QuestTargetIndex {
    public:
        void Add(std::uint32_t quest, std::size_t target) {
            if (!quest) return;
            auto& targets = byQuest_[quest];
            if (targets.empty() || targets.back() != target) targets.push_back(target);
        }
        std::span<const std::size_t> For(std::uint32_t quest) const {
            const auto it = byQuest_.find(quest);
            if (it == byQuest_.end()) return {};
            return it->second;
        }

    private:
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> byQuest_;
    };
}
