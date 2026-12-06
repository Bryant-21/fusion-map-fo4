#pragma once

#include <algorithm>
#include <cstddef>
#include <list>
#include <unordered_map>
#include <utility>
#include <vector>

// A least-recently-used cache whose evicted values are handed back instead of destroyed, so the owner
// can release GPU textures on the render thread.
namespace fo76mm::view {
    template <class K, class V>
    class Lru {
    public:
        explicit Lru(std::size_t capacity) : capacity_(std::max<std::size_t>(1, capacity)) {}

        V* Get(const K& key) {
            const auto it = index_.find(key);
            if (it == index_.end()) return nullptr;
            order_.splice(order_.begin(), order_, it->second);
            return &it->second->second;
        }

        void Put(K key, V value) {
            if (const auto it = index_.find(key); it != index_.end()) {
                evicted_.push_back(std::move(it->second->second));
                order_.erase(it->second);
                index_.erase(it);
            }
            order_.emplace_front(key, std::move(value));
            index_.emplace(std::move(key), order_.begin());
            while (order_.size() > capacity_) {
                evicted_.push_back(std::move(order_.back().second));
                index_.erase(order_.back().first);
                order_.pop_back();
            }
        }

        std::vector<V> TakeEvicted() { return std::exchange(evicted_, {}); }

        std::vector<V> TakeAll() {
            auto all = TakeEvicted();
            for (auto& [_, value] : order_) all.push_back(std::move(value));
            order_.clear();
            index_.clear();
            return all;
        }

        bool Contains(const K& key) const { return index_.contains(key); }
        std::size_t Size() const { return order_.size(); }

    private:
        std::size_t capacity_;
        std::list<std::pair<K, V>> order_;
        std::unordered_map<K, typename std::list<std::pair<K, V>>::iterator> index_;
        std::vector<V> evicted_;
    };
}
