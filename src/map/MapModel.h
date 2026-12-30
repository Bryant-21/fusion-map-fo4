#pragma once

#include "map/view/Markers.h"
#include "map/view/RegionLabels.h"
#include "map/view/Search.h"
#include "map/view/ViewTransform.h"
#include "map/view/Workshop.h"
#include "map/ExplorationTrail.h"
#include "map/EnemyLevel.h"
#include "map/ExplorationFog.h"
#include "map/TerrainSource.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// The UI renders from an immutable snapshot of this state.
namespace fo76mm::swf {
    class Movie;
}

namespace fo76mm {
    inline constexpr const char* kDefaultMapMode = "live";

    struct WorldState {
        std::string id, worldspace, title, image, nukeImage, settingsKey;
        double mapW = 0, mapH = 0, markerScale = 0.75, markerDefaultScale = 0.75;
        bool markerColorize = false, hasBaked = false, playerWorld = true;
        std::string markerColor, markerDefaultColor, markerColorSet;
        std::optional<view::SavedView> savedView;
        topo::Bounds worldBounds;
        std::string terrainPlugin;
        std::uint32_t terrainObject = 0;
        std::string scenePlugin;
        std::uint32_t sceneObject = 0;
        std::vector<view::Marker> markers;
        std::vector<view::RegionLabel> regionLabels;
        std::vector<std::string> favorites;
        std::vector<view::SupplyLine> supplyLines;
        std::vector<std::pair<double, double>> supplyPoints;
        struct Workshop {
            std::string id, name, sym, markerId;
            double px = 0, py = 0;
            bool discovered = false;
            bool underAttack = false;
            std::optional<bool> owned;
            view::WorkshopStats stats;
        };
        std::vector<Workshop> workshops;
        struct MapRef {
            std::string id, title, image;
            double left = 0, top = 0, right = 0, bottom = 0;
            double u0 = 0, v0 = 0, u1 = 1, v1 = 1;
            topo::Request terrain{};
        };
        std::vector<MapRef> availableMaps;
        // The generated country's known towns, in atlas cells with y growing south.
        struct Town {
            std::string name;
            double x = 0, y = 0;
            int size = 0;  // hamlet, town, city
        };
        std::vector<Town> towns;
        double localX = 0, localY = 0;  // what turns the player's exterior coordinates into this map's
    };

    struct ConfigState {
        bool debug = false, fastTravelAllowed = true, freeTravel = false;  // freeTravel: on a vertibird, paid travel is free
        std::string mapMode = kDefaultMapMode;
        bool crt = false, crtCurve = false, crtFlicker = false, showAll = false, fastTravelAll = false, activityOpen = true;
        bool scanlines = false;
        double topoInterval = 0, topoRelief = 2, topoLight = 315;
        bool topoContours = true, topoCoast = true, topoUnderwater = false;
        bool showReputation = true;
        std::string activityTab = "quests";
        view::Layers layers;
        double cursorSpeed = 1.5;   // controller cursor, times the FusionUI.toml base speed
    };

    // Map Options' Reset all: every saved player setting back to its default. The debug toggles (their default comes
    // from FusionMap.toml) and the session state (open panels, layers, travel permission) stay.
    inline void ResetSettings(ConfigState& c) {
        const ConfigState d;
        c.mapMode = d.mapMode;
        c.crt = d.crt, c.crtCurve = d.crtCurve, c.crtFlicker = d.crtFlicker, c.scanlines = d.scanlines;
        c.topoInterval = d.topoInterval, c.topoRelief = d.topoRelief, c.topoLight = d.topoLight;
        c.topoContours = d.topoContours, c.topoCoast = d.topoCoast, c.topoUnderwater = d.topoUnderwater;
        c.showReputation = d.showReputation;
        c.cursorSpeed = d.cursorSpeed;
    }

    struct PreferencesState {
        bool friendly = true, neutral = true, enemies = true, companions = true, corpses = true, vendors = true, legendaryOnly = false, detectedOnly = false,
             alternateColors = false, clusters = true, legend = false, questMarkerPreview = true, paidTravel = false,
             travelFromAllInteriors = false, survivalFastTravel = false, instantFastTravel = false, arrowQuestNames = false;
        double actorRadius = 8192, textScale = 1.0, interfaceScale = 1.0, travelCostMultiplier = 1.0;
        std::string colorblindPalette = "off";
        std::string uiColor = "hud", workshopMode = "standard";
        bool questArt = true;  // the quest's Vault Boy movie on its expanded card
        std::string questTab = "all", questSort = "tracked";  // view::quests::Tabs, Sorts
        std::string mOpens = "fullscreen";  // what M opens: "fullscreen", "pipboy" (the realtime glance) or "standard" (the game's Pip-Boy)
        double glanceRange = 12288;  // the realtime glance map, centre to edge in game units
        bool glanceRealistic = false;  // the realtime glance shows interiors as the colour render
        bool glanceHold = false;  // the realtime glance is up only while the map key is held
        int realisticSize = 8192;  // pixels along a side of the Realistic render
        bool pauseGame = true, recordTrail = true, showTrail = true, fogOfWar = false;
        bool trailAllSessions = false, showSupplyLines = true, interiorDoors = false, outdoorDoors = false, townNames = false, characterInfo = false;
        bool worldSwitcher = true;  // the full-screen map's arrows and counter for other worlds' maps
        bool untrackedQuests = true;
        std::string enemyLevels = "off";  // "off", "tooltips" or "map" (tooltips too)
        double outdoorDoorRange = 4096;  // game units
        bool twelveHourClock = false;
        double trailInterval = 5;
        bool minimap = false, minimapRealistic = false, minimapNorthUp = false;
        std::string minimapShape = "circle", minimapBorder = "hud";
        // Outdoors: "auto" (the full-screen Map Style), "standard", "realistic", "live" or a topography style id.
        std::string minimapStyle = "standard", glanceStyle = "auto";
        double minimapX = 1, minimapY = 0, minimapSize = 260, minimapRange = 8192, minimapOpacity = 1, minimapIconScale = 1;
        double minimapInteriorRange = 4096;  // indoors; minimapRange is outdoors. Interiors are small, so closer.
        // NPC shapes: kMinimapActorShapes. Quest edge: "inside", "on" or "outside" the border.
        std::string minimapEnemyShape = "icon", minimapFriendlyShape = "icon", minimapCompanionShape = "icon", minimapQuestEdge = "inside";
        bool minimapSightOnly = false, minimapEnemiesInCombat = false;
        // B21_Teams members, waiting and sent-home ones included, each with its portrait.
        bool teamMap = true, teamMinimap = true;
        // Fallout 4's four caravan traders at any distance on the full-screen map.
        bool travelingVendors = false;
        // Map Options > Appearance, on every map: "" or "#RRGGBB", over the colorblind palette and color scheme.
        std::string iconEnemyColor, iconFriendlyColor, iconCompanionColor, iconQuestColor, iconPlayerColor;
        std::uint32_t locationCategories = view::AllLocationCategories, savedLocationCategories = view::AllLocationCategories;
    };

    struct TrailState {
        std::string world;
        std::vector<trail::Point> points;
        bool full = false;
        std::uint32_t currentSession = 0;
        std::size_t storedBytes = 0;
    };

    struct FogState {
        std::string world;
        std::vector<fog::Rect> explored;
    };

    // Map pixels.
    struct EnemyLevelsState {
        struct Rect {
            double left, top, right, bottom;
            enemy_level::Danger danger;
        };
        std::string world;
        int playerLevel = 0;
        std::vector<Rect> rects;
    };

    struct Pin {
        std::uint32_t id = 0;
        std::string region, name, category;
        double x = 0, y = 0, px = 0, py = 0;
    };

    struct PlayerState {
        double px = 0, py = 0, deg = 0;
        bool show = false, combat = false;
        double view = 0;  // the camera's heading (fusionhud::ViewYaw), which a third-person body need not face; `deg` is the body's
        std::optional<std::pair<double, double>> region;
        void PlaceInRegion(int offsetX, int offsetY, double x, double y) {
            region.emplace(offsetX + x / 4096., -offsetY - y / 4096.);
        }
        bool operator==(const PlayerState&) const = default;
    };

    // Negative: the game did not report that value.
    struct StatusState {
        bool hasCalendar = false;
        int year = 0, month = 0, day = 0, hour = 0, minute = 0;
        double clock = 0;  // game minutes since midnight
        double caps = -1, scrip = -1, weight = -1, maxWeight = -1;
        double level = -1, health = -1, maxHealth = -1;  // with `weapon`, sent only while characterInfo is on
        std::string weapon;
    };

    struct WaypointState {
        bool show = false;
        double px = 0, py = 0;
    };

    struct NukeTargetingState {
        bool active = false;
        double radiusPx = 0, radiusPxY = 0;
    };

    struct TravelQuote {
        std::uint32_t request = 0;
        std::string world, error, quote, name;
        int cost = 0, caps = 0, discount = 0;
        bool differentRegion = false;
    };


    struct Objective {
        enum class State { Active, Done, Failed };
        std::string text;
        State state = State::Active;
    };
    struct ActivityEntry {
        view::Activity base;
        int stage = 0;
        std::string art;                           // its Vault Boy movie, under Interface
        std::string category = "side";             // view::quests::Category
        int recent = -1;                           // view::quests::Row::recent
        std::vector<Objective> objectives;
        // Event details (Tales SetEventMapData): countdown phase, seconds left when received, difficulty, rewards.
        std::string phase, difficulty;
        std::optional<double> remainingSeconds;
        std::vector<std::string> rewards;
    };
    struct QuestArt {
        std::string path;
        std::shared_ptr<const swf::Movie> movie;   // null: cannot be played
    };
    struct ActivityMarker {
        view::Marker marker;                       // marker.activity links to ActivityEntry::base.id
        std::uint32_t sourceHandle = 0;
        double rx = 0, ry = 0;                     // objective areas: ellipse radii in map pixels
        bool area = false, inside = false;
        std::optional<double> distance;            // world units from the player
    };
    struct MissionChoice {
        int id = 0;
        std::string label, image, quest;
    };
    struct MissionSource {
        bool present = false, ready = false;
        bool active = false;                       // raids: a run is in progress
        std::vector<MissionChoice> choices;
        std::optional<double> fullRewardReadyAt;   // Daily Ops only
        std::vector<std::string> markers;          // raids: map marker ids ("%X" of the ref) that start the raid
    };
    struct ActivitiesState {
        std::string world;
        std::vector<ActivityEntry> entries;
        std::vector<ActivityMarker> markers;
        std::vector<WorldState::Workshop> workshops;
        std::vector<ActivityMarker> areas;
        MissionSource dailyOps, expeditions, raids;
        bool challengesAvailable = false;
        std::string challengesSummary;             // "Daily 2/3 · Weekly 1/5"
        std::uint64_t sequence = 0;                // bumps on every accepted payload (countdowns restart)
    };

    // The raid a location marker starts, or null when Tales/its raid controller is absent or the marker is not a raid's.
    const MissionChoice* RaidForMarker(const ActivitiesState& activities, const std::string& markerId);
    // The abandon choice (id 1) of the raid a marker starts, only while that raid is running.
    const MissionChoice* RaidAbandonForMarker(const ActivitiesState& activities, const std::string& markerId);

    // Pixels travel separately (MapModel::PushPhotoImage).
    struct PhotoInfo {
        std::string id, name, provenance;
        std::int64_t modified = 0;
        int width = 0, height = 0;
    };
    struct PhotoGalleryState {
        bool known = false, providerAvailable = false, available = false, captureEnabled = false;
        std::string error;
        std::vector<PhotoInfo> photos;
        std::uint64_t sequence = 0;
    };
    struct PhotoImage {
        std::string id, purpose, error;
        std::uint32_t requestId = 0;
        int width = 0, height = 0;
        std::vector<std::uint8_t> rgba;
    };

    // In map pixels.
    struct OverlaysState {
        struct Zone {
            double px = 0, py = 0, rx = 0, ry = 0;
            std::string label;
            std::optional<double> remaining;  // launch countdown while inbound, then the zone's lifetime
            bool inbound = false;
        };
        std::vector<Zone> zones;
        std::vector<std::vector<std::pair<double, double>>> exclusions;
    };

    struct ReputationRow {
        std::string code, name, tier;
        double value = 0, progress = 0, remaining = 0;
        bool maximum = false;
        int tierIndex = -1;
    };
    struct ReputationState {
        std::vector<ReputationRow> factions;
        std::unordered_map<std::string, std::string> labels;
    };
    struct RespawnChoice {
        std::uint32_t id = 0;
        std::string name;
        double px = 0, py = 0;
        bool onMap = false;   // off-image choices are listed without a marker
    };
    struct RespawnState {
        bool active = false;
        std::uint32_t sequence = 0;
        std::vector<RespawnChoice> choices;
        std::unordered_map<std::string, std::string> labels;
        std::string notice;
        std::uint64_t notices = 0;                 // bumps on every notice, even a repeated one
    };

    // In `world`'s map pixels.
    struct LiveMarkersState {
        struct Route {
            double ax = 0, ay = 0, bx = 0, by = 0;
        };
        std::string world;
        std::vector<view::Marker> markers;
        std::vector<Route> routes;
    };

    struct DestinationPickState {
        bool active = false;
        std::uint32_t sequence = 0;
        std::string title, label;
    };

    struct InfestationsState {
        struct Layer {
            std::string src;
            double scale = 0, period = 0;
        };
        struct Fog {
            double px = 0, py = 0, radius = 0;
            bool discovered = false;
            std::optional<std::pair<double, double>> site;
            std::string name;
        };
        std::string world;
        std::uint32_t session = 0;
        std::vector<Layer> layers;
        std::vector<Fog> fogs;
    };

    // An interior's floors, bottom first; shown -1 = all of them together.
    struct FloorState {
        int count = 1, shown = -1;
    };

    struct MapState {
        std::shared_ptr<const WorldState> world;
        std::shared_ptr<const ConfigState> config = std::make_shared<ConfigState>();
        std::shared_ptr<const PreferencesState> preferences = std::make_shared<PreferencesState>();
        std::shared_ptr<const TrailState> trail = std::make_shared<TrailState>();
        std::shared_ptr<const std::vector<Pin>> pins = std::make_shared<std::vector<Pin>>();
        std::shared_ptr<const std::unordered_map<std::uint32_t, int>> discovery =
            std::make_shared<std::unordered_map<std::uint32_t, int>>();
        // Marker object id -> ever cleared, sent with setDiscovery.
        std::shared_ptr<const std::unordered_map<std::uint32_t, bool>> cleared =
            std::make_shared<std::unordered_map<std::uint32_t, bool>>();
        std::shared_ptr<const FogState> fog = std::make_shared<FogState>();
        std::shared_ptr<const EnemyLevelsState> enemyLevels = std::make_shared<EnemyLevelsState>();
        std::shared_ptr<const PlayerState> player = std::make_shared<PlayerState>();
        std::shared_ptr<const StatusState> status = std::make_shared<StatusState>();
        std::shared_ptr<const WaypointState> waypoint = std::make_shared<WaypointState>();
        std::shared_ptr<const NukeTargetingState> nuke = std::make_shared<NukeTargetingState>();
        std::shared_ptr<const TravelQuote> travelQuote;
        std::shared_ptr<const TravelQuote> travelPreview;
        std::shared_ptr<const ActivitiesState> activities = std::make_shared<ActivitiesState>();
        std::shared_ptr<const QuestArt> questArt;  // the last one asked for
        // Apart from `activities`: NPCs update ten times a second.
        std::shared_ptr<const std::vector<view::Marker>> actors = std::make_shared<std::vector<view::Marker>>();
        std::shared_ptr<const PhotoGalleryState> photos = std::make_shared<PhotoGalleryState>();
        std::shared_ptr<const OverlaysState> overlays = std::make_shared<OverlaysState>();
        std::shared_ptr<const ReputationState> reputation = std::make_shared<ReputationState>();
        std::shared_ptr<const RespawnState> respawn = std::make_shared<RespawnState>();
        std::shared_ptr<const InfestationsState> infestations = std::make_shared<InfestationsState>();
        std::shared_ptr<const LiveMarkersState> liveMarkers = std::make_shared<LiveMarkersState>();
        std::shared_ptr<const DestinationPickState> destinationPick = std::make_shared<DestinationPickState>();
        std::uint32_t accent = 0xFFA0E018;  // IM_COL32 order (ABGR) of #18e0a0
        std::uint32_t hudColor = 0xFFFFFFFF;
        FloorState floors;
        bool gamepad = false, interiorView = false, interiorAvailable = false;
        std::uint64_t showCount = 0, hideCount = 0, sessionResets = 0, centerRequests = 0;
        // Set when the Pip-Boy's "Show on Map" picks a marker id (for a quest, its "a<quest>_" prefix).
        std::string centerMarker;
        std::uint64_t centerMarkerRequests = 0;
        std::string pinEditResult;
        std::uint64_t pinEditResults = 0;  // bumps on every result, even a repeated one

        void UseInteriorSurface(const MapState& local);
    };

    class MapModel {
    public:
        static MapModel& Get();
        static MapModel& Hud();

        // Game thread. Unknown names and malformed payloads are ignored.
        void Apply(std::string_view name, std::string_view payload);
        // Render thread: shows a setting the UI just persisted at once; the game's next setConfig /
        // setMapPreferences replaces it.
        void SetConfig(ConfigState config);
        void SetPreferences(PreferencesState preferences);
        void ShareSettings(const MapState& source);
        void SetTrail(TrailState trail);
        void SetFog(FogState fog);
        void SetEnemyLevels(EnemyLevelsState levels);
        // Game thread.
        void SetPlayer(PlayerState player);
        void SetQuestArt(QuestArt art);
        bool HasWorld();
        // Render thread: a consistent copy of the part pointers.
        MapState Snapshot();
        std::vector<std::string> TakeNotices();
        // Photo pixels skip JSON: the game thread queues decoded images, the render thread takes them in order.
        void PushPhotoImage(PhotoImage image);
        std::vector<PhotoImage> TakePhotoImages();
        void Reset();

    private:
        std::mutex mutex_;
        MapState state_;
        std::vector<std::string> notices_;
        std::vector<PhotoImage> photoImages_;
        std::uint64_t sequence_ = 0;
    };
}
