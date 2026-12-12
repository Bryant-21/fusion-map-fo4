#pragma once
#include <nlohmann/json.hpp>
#include <cmath>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <set>
#include <vector>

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
            std::scoped_lock lock(mutex_); pins_ = pins; ++revision_; return true;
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
                pins_.push_back(std::move(pin)); ++revision_; return id;
            }
            if (!Valid(pin)) return 0;
            for (auto& old : pins_) if (old["id"] == id && old["region"] == pin["region"]) {
                old = std::move(pin); ++revision_; return id;
            }
            return 0;
        }
        bool Remove(std::uint32_t id, const std::string& region) {
            std::scoped_lock lock(mutex_);
            for (auto it = pins_.begin(); it != pins_.end(); ++it) if ((*it)["id"] == id && (*it)["region"] == region) {
                pins_.erase(it); ++revision_; return true;
            }
            return false;
        }
        void Clear() { std::scoped_lock lock(mutex_); pins_ = nlohmann::json::array(); ++revision_; }

        struct CompassPin {
            double x = 0, y = 0;
            std::string name;
        };
        // `region`: a map pack's worldspace, or "interior:<cell FormID>".
        static std::vector<CompassPin> InRegion(const nlohmann::json& pins, std::string_view region) {
            std::vector<CompassPin> out;
            if (region.empty() || !pins.is_array()) return out;
            for (const auto& pin : pins)
                if (Valid(pin) && pin["region"].get_ref<const std::string&>() == region)
                    out.push_back({pin["x"].get<double>(), pin["y"].get<double>(), pin["name"].get<std::string>()});
            return out;
        }
        // Cached: the compass asks every frame or two.
        template <class Region>
        std::shared_ptr<const std::vector<CompassPin>> Compass(std::uint32_t cell, Region&& region) {
            std::scoped_lock lock(mutex_);
            if (!compass_ || compassCell_ != cell || compassRevision_ != revision_) {
                compass_ = std::make_shared<const std::vector<CompassPin>>(InRegion(pins_, region()));
                compassCell_ = cell;
                compassRevision_ = revision_;
            }
            return compass_;
        }
        static void RegisterCompass();

        void WriteCoSave(const F4SE::SerializationInterface*);
        bool LoadRecord(const F4SE::SerializationInterface*, std::uint32_t type, std::uint32_t version, std::uint32_t length);
    private:
        mutable std::mutex mutex_;
        nlohmann::json pins_ = nlohmann::json::array();
        std::uint64_t revision_ = 0, compassRevision_ = 0;
        std::uint32_t compassCell_ = 0;
        std::shared_ptr<const std::vector<CompassPin>> compass_;
    };
}
