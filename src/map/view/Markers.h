#pragma once

#include "map/view/ViewTransform.h"
#include "map/view/LocationFilters.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace fo76mm::view {
    enum class MarkerKind : std::uint8_t { Location, Quest, Event, Actor, Pin, Cluster };

    struct Marker {
        std::string id, name, sym;
        double px = 0, py = 0;
        MarkerKind kind = MarkerKind::Location;
        int st = 0;  // live discovery state 0/1/2
        bool ft = true;
        bool disabled = false;
        std::optional<double> travelMin, distance;  // game minutes; game units from the player
        bool workshop = false, tracked = true, favorite = false;
        std::string interior;  // name of the interior travel point, empty for exterior markers
        std::string favoriteKey, destination, activity, pinCategory;
        std::string locationCategory;
        std::string town;  // set on the one marker that names its town on the far map
        bool hostile = false, neutral = false, companion = false, pet = false, detected = false, dead = false, vendor = false;
        bool traveling = false;  // a traveling merchant: its own brahmin icon
        bool seen = true;  // an NPC the player has line of sight to; sent only for the minimap's sight filter
        double deg = 0;  // an NPC's heading, as the player's
        int level = 0, stars = 0;
        int enemyLevel = 0;  // expected at this location; 0: matches the player
        std::vector<std::size_t> members;  // clusters: indices into the source list
        bool mainQuest = false;
        int floor = -1;  // of an interior with several; -1 = not known
        std::uint32_t team = 0;  // a B21_Teams member's form ID, drawn with its portrait
        int teamPlace = 0;  // B21Teams_Place: following, waiting, sent home
    };

    // The last-used power armor: always shown, never grouped, filtered or travelled to.
    inline constexpr std::string_view PowerArmorId = "powerArmor";

    struct Layers {
        bool locations = true, quests = true, actors = true, events = true, zones = true;
    };

    struct ActorFilters {
        bool friendly = true, neutral = true, enemies = true, companions = true, legendaryOnly = false, detectedOnly = false;
        bool corpses = true, vendors = true;
    };

    struct VisibilityContext {
        Layers layers;
        ActorFilters actors;
        std::uint32_t locationCategories = AllLocationCategories;
        bool showAll = false, nukeTargeting = false, playerWorld = true;
        const std::unordered_map<std::uint32_t, int>* discovery = nullptr;
        std::function<bool(const Marker&)> isSupplyLocation;
        bool doors = true, untrackedQuests = true;
        int floor = -1;  // the interior floor shown; -1 = all
    };

    int StateOf(const Marker& m, const VisibilityContext& ctx);

    struct CollectionProgress {
        int discovered = 0, markers = 0, cleared = 0, clearable = 0;
    };
    // Discovered (state 2) enabled named locations, and the clearable ones (keys of `cleared`: marker object id ->
    // ever cleared) cleared at least once.
    CollectionProgress CountCollection(const std::vector<Marker>& list, const VisibilityContext& ctx,
                                       const std::unordered_map<std::uint32_t, bool>& cleared);
    bool IsActivity(const Marker& m);
    bool NormalLocationVisible(const Marker& m, const VisibilityContext& ctx);
    bool IsShown(const Marker& m, const VisibilityContext& ctx);
    bool HasDiscoveredTravel(const Marker& m, const VisibilityContext& ctx);
    bool CanTravel(const Marker& m, const VisibilityContext& ctx, bool ftAll, bool fastTravelAllowed);
    bool UsesFullPalette(const Marker& m, const VisibilityContext& ctx);

    double MarkerBaseScreenSize(double viewportHeight);
    double MarkerScreenSize(double viewportHeight, double worldMarkerScale, double relativeZoom);
    double ActorScreenSize(double viewportHeight);
    // Fusion UI's shared key for an actor, as the HUD compass and nameplates draw it.
    std::string_view ActorIconKey(const Marker& m, const ActorFilters& filters);

    std::string PinCategoryName(std::string_view category);
    std::string ActorDetails(const Marker& m);
    struct GameClock;
    std::string TipText(const Marker& m, const VisibilityContext& ctx, const GameClock& clock);  // "\n" separates the two lines

    // Even-odd; a point on an edge counts as inside.
    bool PointInPolygon(const std::vector<std::pair<double, double>>& polygon, double x, double y);
    std::string ZoneLabel(const std::string& label, std::optional<double> remaining, bool inbound);

    // iconKey: the key drawn for a marker symbol (MapClient::MarkerKey); unset = the symbol itself.
    std::optional<std::size_t> MarkerAt(const std::vector<Marker>& list, const VisibilityContext& ctx, const View& v,
                                        double sx, double sy, double markerSize, double actorSize,
                                        const std::function<std::string(std::string_view)>& iconKey = {});
    std::vector<Marker> GroupMarkers(const std::vector<Marker>& list, const VisibilityContext& ctx, const View& v,
                                     Viewport vp, double relativeZoom, bool clustersEnabled);
}
