#pragma once

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstdint>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace fo76mm::routes {
    // public cross-plugin wire contract
    // Any F4SE plugin can draw a route on this map and ask the player to pick a destination, without linking against
    // it. Copy the block down to "end wire contract" (it needs only <cstdint>), put versioned JSON in a RouteMessage
    // and send it:
    //
    //     const std::string json = R"({"op":"route","version":1,"id":"MyPlugin.ship","label":"Ship",)"
    //         R"("from":{"world":60,"x":0,"y":0},"to":{"world":60,"x":5000,"y":-2000},"toLabel":"Ship's destination"})";
    //     RouteMessage m{kMessageType, kVersion, json.c_str(), static_cast<std::uint32_t>(json.size()), 0, nullptr};
    //     F4SE::GetMessagingInterface()->Dispatch(kMessageType, &m, sizeof(m), kReceiverPluginName);
    //     // m.accepted == 1: the map took it
    //
    // Sender -> map ("world" is a WRLD's runtime FormID; every object carries "version":1):
    //   {"op":"route","version":1,"id":"...","label":"...","from":{"world":N,"x":f,"y":f},"to":{"world":N,"x":f,"y":f},
    //    "toLabel":"...","icon":"..."}     registers or replaces (same id) one of at most 64 routes; label, toLabel
    //                                      and icon (the destination's atlas icon) are optional
    //   {"op":"routeClear","version":1,"id":"..."}
    //   {"op":"pickDestination","version":1,"sequence":N,"title":"...","label":"..."}     needs `reply`
    //   {"op":"pickClose","version":1,"sequence":N}                                      withdraws it, no reply
    // Map -> sender, through `reply`, once per accepted pickDestination:
    //   {"op":"destinationPicked","version":1,"sequence":N,"world":<root WRLD of the map>,"x":f,"y":f,"z":f,"name":"..."}
    //       (z and name only when the player picked a location)
    //   {"op":"destinationCancelled","version":1,"sequence":N}
    // Limits: id 1-63 bytes, label/toLabel/title up to 95, icon up to 63. Routes are not saved: re-send them after each
    // game load (the map drops them all on new game and load).
    inline constexpr const char* kReceiverPluginName = "FusionMap";
    inline constexpr std::uint32_t kMessageType = 0x42325254U;  // 'B','2','R','T'
    inline constexpr std::uint32_t kVersion = 1U;
    using ReplyFn = void (*)(const char* json);  // called on the game thread; must stay valid for the plugin's lifetime
    struct RouteMessage {
        std::uint32_t magic;     // kMessageType
        std::uint32_t version;   // kVersion
        const char* json;        // UTF-8, valid only during the Dispatch call
        std::uint32_t length;    // bytes of json
        std::uint32_t accepted;  // out: the map sets 1 when it acted on the message
        ReplyFn reply;           // pickDestination only (may be null otherwise)
    };
    static_assert(sizeof(RouteMessage) == 32);
    // end public cross-plugin wire contract

    inline constexpr std::size_t kMaxRoutes = 64;
    inline constexpr std::size_t kMaxIdBytes = 63, kMaxLabelBytes = 95, kMaxIconBytes = 63;

    struct Point {
        std::uint32_t world = 0;
        double x = 0, y = 0;
    };

    struct Route {
        std::string id, label, toLabel, icon;
        Point from, to;
    };

    struct Request {
        std::string op;
        Route route;
        std::uint32_t sequence = 0;
        std::string title, label;
    };

    namespace detail {
        inline bool Text(const nlohmann::json& j, const char* key, std::size_t maxBytes, bool required, std::string& out,
                         std::string& error) {
            const auto it = j.find(key);
            if (it == j.end()) {
                if (required) error = std::string(key) + " is missing";
                return !required;
            }
            if (!it->is_string()) {
                error = std::string(key) + " is not a string";
                return false;
            }
            out = it->get<std::string>();
            if ((required && out.empty()) || out.size() > maxBytes) {
                error = std::string(key) + " is empty or longer than " + std::to_string(maxBytes) + " bytes";
                return false;
            }
            return true;
        }

        inline bool Unsigned(const nlohmann::json& j, const char* key, std::uint32_t& out, std::string& error) {
            const auto it = j.find(key);
            if (it == j.end() || !it->is_number_unsigned() || it->get<std::uint64_t>() > std::numeric_limits<std::uint32_t>::max()) {
                error = std::string(key) + " is not an unsigned 32-bit number";
                return false;
            }
            out = it->get<std::uint32_t>();
            return true;
        }

        inline bool PointOf(const nlohmann::json& j, const char* key, Point& out, std::string& error) {
            const auto it = j.find(key);
            if (it == j.end() || !it->is_object()) {
                error = std::string(key) + " is not an object";
                return false;
            }
            if (!Unsigned(*it, "world", out.world, error)) return false;
            const auto x = it->find("x"), y = it->find("y");
            if (out.world == 0 || x == it->end() || y == it->end() || !x->is_number() || !y->is_number() ||
                !std::isfinite(x->get<double>()) || !std::isfinite(y->get<double>())) {
                error = std::string(key) + " needs a world other than 0 and finite x, y";
                return false;
            }
            out.x = x->get<double>();
            out.y = y->get<double>();
            return true;
        }
    }

    inline std::optional<Request> Parse(std::string_view json, std::string& error) {
        const auto j = nlohmann::json::parse(json, nullptr, false);
        if (!j.is_object()) {
            error = "not a JSON object";
            return std::nullopt;
        }
        const auto version = j.find("version");
        if (version == j.end() || !version->is_number_unsigned() || version->get<std::uint64_t>() != kVersion) {
            error = "version is not 1";
            return std::nullopt;
        }
        Request r;
        if (!detail::Text(j, "op", 32, true, r.op, error)) return std::nullopt;
        bool valid = false;
        if (r.op == "route") {
            valid = detail::Text(j, "id", kMaxIdBytes, true, r.route.id, error) &&
                    detail::Text(j, "label", kMaxLabelBytes, false, r.route.label, error) &&
                    detail::Text(j, "toLabel", kMaxLabelBytes, false, r.route.toLabel, error) &&
                    detail::Text(j, "icon", kMaxIconBytes, false, r.route.icon, error) &&
                    detail::PointOf(j, "from", r.route.from, error) && detail::PointOf(j, "to", r.route.to, error);
        } else if (r.op == "routeClear") {
            valid = detail::Text(j, "id", kMaxIdBytes, true, r.route.id, error);
        } else if (r.op == "pickDestination") {
            valid = detail::Unsigned(j, "sequence", r.sequence, error) &&
                    detail::Text(j, "title", kMaxLabelBytes, false, r.title, error) &&
                    detail::Text(j, "label", kMaxLabelBytes, false, r.label, error);
        } else if (r.op == "pickClose") {
            valid = detail::Unsigned(j, "sequence", r.sequence, error);
        } else {
            error = "unknown op '" + r.op + "'";
        }
        if (!valid) return std::nullopt;
        return r;
    }

    // A sender registering new ids in a loop must not grow the list without bound.
    class RouteStore {
    public:
        bool Put(Route route) {
            std::scoped_lock lock(mutex_);
            for (auto& existing : routes_)
                if (existing.id == route.id) {
                    existing = std::move(route);
                    return true;
                }
            if (routes_.size() >= kMaxRoutes) return false;
            routes_.push_back(std::move(route));
            return true;
        }
        void Erase(std::string_view id) {
            std::scoped_lock lock(mutex_);
            std::erase_if(routes_, [&](const Route& r) { return r.id == id; });
        }
        void Clear() {
            std::scoped_lock lock(mutex_);
            routes_.clear();
        }
        std::vector<Route> All() const {
            std::scoped_lock lock(mutex_);
            return routes_;
        }

    private:
        mutable std::mutex mutex_;
        std::vector<Route> routes_;
    };

    inline RouteStore& Store() {
        static RouteStore store;
        return store;
    }

    class PickSession {
    public:
        struct Open {
            std::uint32_t sequence = 0;
            ReplyFn reply = nullptr;
        };
        void Begin(std::uint32_t sequence, ReplyFn reply) { open_ = Open{sequence, reply}; }
        bool Withdraw(std::uint32_t sequence) {
            if (!open_ || open_->sequence != sequence) return false;
            open_.reset();
            return true;
        }
        std::optional<Open> Finish() { return std::exchange(open_, std::nullopt); }
        bool Active() const { return open_.has_value(); }
        std::uint32_t Sequence() const { return open_ ? open_->sequence : 0; }

    private:
        std::optional<Open> open_;
    };

    struct Destination {
        std::uint32_t world = 0;
        double x = 0, y = 0;
        std::optional<double> z;  // set with `name`, only for a picked location
        std::string name;
    };

    inline std::string PickedReply(std::uint32_t sequence, const Destination& d) {
        nlohmann::json j{{"op", "destinationPicked"}, {"version", kVersion}, {"sequence", sequence}, {"world", d.world},
                         {"x", d.x}, {"y", d.y}};
        if (d.z) {
            j["z"] = *d.z;
            j["name"] = d.name;
        }
        return j.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace);
    }

    inline std::string CancelledReply(std::uint32_t sequence) {
        return nlohmann::json{{"op", "destinationCancelled"}, {"version", kVersion}, {"sequence", sequence}}.dump();
    }

    void OnPluginMessage(void* message);  // an F4SE::MessagingInterface::Message*, from Main.cpp's listener
}
