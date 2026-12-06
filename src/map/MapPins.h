#pragma once
#include <nlohmann/json.hpp>
#include <cmath>
#include <mutex>
#include <string>
#include <set>

namespace F4SE { class SerializationInterface; }

namespace fo76mm {
    class MapPins {
    public:
        static MapPins& Get();
        static bool Valid(const nlohmann::json& pin) {
            if (!pin.is_object() || !pin.contains("id") || !pin["id"].is_number_unsigned() ||
                pin["id"].get<std::uint64_t>() == 0 || pin["id"].get<std::uint64_t>() > UINT32_MAX) return false;
            for (const auto* key : {"region", "name", "category"})
                if (!pin.contains(key) || !pin[key].is_string() || pin[key].get_ref<const std::string&>().empty() ||
                    pin[key].get_ref<const std::string&>().size() > 384) return false;
            for (const auto* key : {"x", "y"})
                if (!pin.contains(key) || !pin[key].is_number() || !std::isfinite(pin[key].get<double>())) return false;
            return pin["category"] == "note" || pin["category"] == "loot" || pin["category"] == "return" || pin["category"] == "home";
        }
        nlohmann::json Snapshot() const { std::scoped_lock lock(mutex_); return pins_; }
        bool Restore(const nlohmann::json& pins) {
            if (!pins.is_array() || pins.size() > 256) return false;
            std::set<std::uint32_t> ids;
            for (const auto& pin : pins) if (!Valid(pin) || !ids.insert(pin["id"].get<std::uint32_t>()).second) return false;
            std::scoped_lock lock(mutex_); pins_ = pins; return true;
        }
        std::uint32_t Put(nlohmann::json pin) {
            if (!pin.is_object() || (pin.contains("id") && (!pin["id"].is_number_unsigned() || pin["id"].get<std::uint64_t>() > UINT32_MAX))) return 0;
            std::scoped_lock lock(mutex_);
            std::uint32_t id = pin.value("id", 0U);
            if (id == 0) {
                if (pins_.size() >= 256) return 0;
                id = 1;
                for (const auto& old : pins_) id = std::max(id, old["id"].get<std::uint32_t>());
                if (!pins_.empty()) { if (id == UINT32_MAX) return 0; ++id; }
                pin["id"] = id;
                if (!Valid(pin)) return 0;
                pins_.push_back(std::move(pin)); return id;
            }
            if (!Valid(pin)) return 0;
            for (auto& old : pins_) if (old["id"] == id && old["region"] == pin["region"]) {
                old = std::move(pin); return id;
            }
            return 0;
        }
        bool Remove(std::uint32_t id, const std::string& region) {
            std::scoped_lock lock(mutex_);
            for (auto it = pins_.begin(); it != pins_.end(); ++it) if ((*it)["id"] == id && (*it)["region"] == region) {
                pins_.erase(it); return true;
            }
            return false;
        }
        void Clear() { std::scoped_lock lock(mutex_); pins_ = nlohmann::json::array(); }
        void WriteCoSave(const F4SE::SerializationInterface*);
        bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type, std::uint32_t version, std::uint32_t length);
    private:
        mutable std::mutex mutex_;
        nlohmann::json pins_ = nlohmann::json::array();
    };
}
