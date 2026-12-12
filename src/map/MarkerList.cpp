#include "map/MarkerList.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string_view>
#include <unordered_map>

namespace fo76mm {
    namespace {
        std::optional<std::uint64_t> HexPrefix(const std::string& id) {
            std::size_t digits = 0;
            std::uint64_t value = 0;
            for (const char c : id) {
                const int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                if (v < 0 || ++digits > 15) break;
                value = value * 16 + static_cast<std::uint64_t>(v);
            }
            if (digits == 0) return std::nullopt;
            return value;
        }

        bool ValidMapPoint(double px, double py, const WorldState& world) {
            return std::isfinite(px) && std::isfinite(py) && px >= 0 && py >= 0 && px <= world.mapW && py <= world.mapH;
        }

        void AppendActors(std::vector<view::Marker>& out, const WorldState& world, const ActivitiesState* activities,
                          const std::vector<view::Marker>& actors) {
            if (!activities || activities->sequence == 0 || !world.playerWorld) return;
            for (const auto& actor : actors)
                if (ValidMapPoint(actor.px, actor.py, world)) out.push_back(actor);
        }

        void AppendPins(std::vector<view::Marker>& out, const WorldState& world, const std::vector<Pin>& pins) {
            for (const auto& pin : pins) {
                if (pin.id == 0 || !ValidMapPoint(pin.px, pin.py, world)) continue;
                view::Marker m;
                m.id = "pin:" + std::to_string(pin.id);
                m.kind = view::MarkerKind::Pin;
                m.name = pin.name;
                m.sym = "b21_Pin_" + pin.category;
                m.pinCategory = pin.category;
                m.px = pin.px;
                m.py = pin.py;
                m.ft = false;
                out.push_back(std::move(m));
            }
        }
    }

    bool EventsAvailable(const WorldState& world) {
        const auto& name = world.worldspace.empty() ? world.id : world.worldspace;
        return std::equal(name.begin(), name.end(), std::string_view("appalachia").begin(), std::string_view("appalachia").end(),
                          [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
    }

    std::vector<view::Marker> MergeMarkers(const WorldState& world, const std::vector<BakedMarker>& baked,
                                           const std::vector<Pin>& pins, const ActivitiesState* activities,
                                           const LiveMarkersState* live, const std::vector<view::Marker>* actors) {
        std::unordered_map<std::uint64_t, const BakedMarker*> byId;
        for (const auto& b : baked)
            if (const auto key = HexPrefix(b.id)) byId[*key] = &b;

        std::vector<view::Marker> merged = world.markers;
        for (auto& m : merged) {
            const auto key = HexPrefix(m.id);
            const auto it = key ? byId.find(*key) : byId.end();
            if (it == byId.end()) continue;
            if (!it->second->sym.empty() && m.sym != "b21_Camp" && m.sym != "b21_SurvivalTent") m.sym = it->second->sym;
        }
        if (activities && activities->sequence != 0) {
            std::erase_if(merged, [](const view::Marker& m) { return m.kind == view::MarkerKind::Quest; });
            const bool events = EventsAvailable(world);
            const auto first = static_cast<std::ptrdiff_t>(merged.size());
            for (const auto& target : activities->markers) {
                const auto& m = target.marker;
                if (target.area || !ValidMapPoint(m.px, m.py, world) || (!events && m.kind == view::MarkerKind::Event)) continue;
                merged.push_back(m);
            }
            // Later markers draw on top, so tracked quests go last.
            std::stable_partition(merged.begin() + first, merged.end(),
                                  [](const view::Marker& m) { return m.kind == view::MarkerKind::Quest && !m.tracked; });
        }
        if (actors) AppendActors(merged, world, activities, *actors);
        AppendPins(merged, world, pins);
        if (live && live->world == world.id) {
            // setWorld's dynamic markers ("~" ids) are a snapshot from when the world was shown.
            std::erase_if(merged, [](const view::Marker& m) { return m.id.starts_with('~'); });
            for (const auto& m : live->markers)
                if (ValidMapPoint(m.px, m.py, world)) merged.push_back(m);
        }
        return merged;
    }

    bool LocalMarkers::Sync(const MapState& model) {
        const bool newWorld = world_ != model.world;
        const bool newActivities = newWorld || activities_ != model.activities;
        const bool newActors = newActivities || actorSource_ != model.actors;
        if (newActivities) places = MergeMarkers(*model.world, {}, {}, model.activities.get());
        if (newActors) {
            actors.clear();
            AppendActors(actors, *model.world, model.activities.get(), *model.actors);
        }
        if (newWorld || pinSource_ != model.pins) {
            pins.clear();
            AppendPins(pins, *model.world, *model.pins);
        }
        world_ = model.world;
        activities_ = model.activities;
        actorSource_ = model.actors;
        pinSource_ = model.pins;
        return newActors;
    }
}
