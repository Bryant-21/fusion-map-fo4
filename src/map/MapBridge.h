#pragma once
#include "pch.h"
#include <nlohmann/json_fwd.hpp>
#include <array>
#include <set>
#include <unordered_map>
#include <chrono>
#include "map/MapPackLoader.h"
#include "map/OutdoorDoorPolicy.h"
#include "map/RouteLink.h"
#include "map/TravelCost.h"
#include "fusionframework/TalesMapContract.h"

namespace fo76mm {
    class MapBridge {
    public:
        static MapBridge& Get();
        static MapBridge& Displayed();

        // Called at kGameDataReady.
        void Install();
        static std::unordered_map<std::string, void (*)(const char*)> NativeHandlers();
        void Emit(const char* name, std::string_view payload);

        bool IsOpen() const { return open_; }
        // The world the live map may draw `pack` in: the open full-screen map shows that drawn pack and the
        // player stands outdoors, with no loading screen up.
        RE::TESWorldSpace* LiveWorld(const std::string& pack) const;
        // Map Options -> M opens: the realtime Pip-Boy glance instead of the full-screen map.
        bool OpensPipboy() const { return opensPipboy_; }
        // Map Options -> M opens: the game's own Pip-Boy, on its MAP page.
        bool OpensStandardPipboy() const { return opensStandardPipboy_; }
        // Map Options -> Pip-Boy map: Hold.
        bool GlanceHold() const { return glanceHold_; }
        // The Pip-Boy's MAP tab shows the same map; its UI requests count as an open map until the Pip-Boy closes.
        bool PreparePipboyMap();
        void ClosePipboyMap();
        void RefreshSettings();
        void UpdateHudMap(bool refreshWorld = false);
        void ToggleInteriorMap();
        void StepFloor(const std::string& step);

        void Toggle();
        void Close();

        bool BeginNukeTargetSelection(float radius);
        std::uint32_t NukeTargetSelectionState() const { return nukeTargetState_; }
        float NukeTargetWorldX() const { return nukeTargetWorldX_; }
        float NukeTargetWorldY() const { return nukeTargetWorldY_; }
        std::uint32_t NukeTargetWorldID() const { return nukeTargetWorld_; }
        void ResetNukeTargetSelection();
        void ConfirmNukeTarget(double px, double py);
        void CancelNukeTargetSelection();
        bool SetNukeMapData(RE::TESWorldSpace* world, const char* json);
        bool SetEventMapData(RE::TESQuest* quest, const char* json);
        void ClearSession();
        void RefreshActivities();
        void SetQuestTracked(std::uint32_t formID, bool tracked);
        void LaunchMission(const std::string& kind, int choice);
        void PhotoGallery(const std::string& request);
        void Input(const char* action, double x = 0, double y = 0);
        void CycleWorld(int direction, const std::string& expectedWorld, const std::string& target = {});
        void CenterPlayer();
        std::uint32_t ActivateNukeLayer(RE::TESObjectREFR* center, float radius);

        // Tales respawn: the map shows the choices (opening itself if needed) and answers through `reply`.
        bool BeginRespawnSelection(std::uint32_t sequence, std::uint32_t world, const nlohmann::json& choices,
                                   const nlohmann::json& labels, fusionframework::tales_map::ReplyFn reply);
        void EndRespawnSelection(std::uint32_t sequence);
        void Respawn(const std::string& request);   // UI: {"op":"select","id":N} or {"op":"cancel"}

        void BeginDestinationPick(std::uint32_t sequence, const std::string& title, const std::string& label,
                                  routes::ReplyFn reply);
        void WithdrawDestinationPick(std::uint32_t sequence);
        // UI: {"op":"confirm","world":"<pack id>","px":f,"py":f[,"marker":"<location marker id>"]} or {"op":"cancel"}
        void DestinationPick(const std::string& request);
        // Any thread.
        static void RequestLiveMarkers();

        // Gated on discovery unless ftAll; `interior` travels to the marker's linked interior arrival point.
        // Marshals to the game thread.
        void Travel(std::uint64_t id, bool ftAll, const std::string& expectedWorld, bool interior,
            std::uint32_t request, std::uint32_t quote, bool previewOnly = false);

        // px, py are map pixels.
        void AddWaypoint(double px, double py);
        void ClearWaypoint();
        void EditPin(const std::string& json);
        void SetMapPreferences(const std::string& json);
        void ToggleMinimap();
        void SampleTrail();
        void ClearTrail(const std::string& json);

        // UI requests, already on the game thread.
        void OnCloseRequested();

        // Marshals to the game thread.
        void OnLoadingDone();

    private:
        explicit MapBridge(bool hud = false) : hud_(hud) {}
        static MapBridge& HudBridge();
        bool hud_ = false, interiorView_ = false;
        std::uint32_t interiorCell_ = 0;
        std::vector<float> floorCuts_;
        std::string lastFloors_;
        MapPack interiorPack_;
        // The HUD map's frame and the player's window in it, which move while the country stays one world.
        std::array<double, 6> hudFrame_{};
        std::chrono::steady_clock::time_point nextHudActors_, nextHudQuests_;
        // The minimap's sight filter: by actor form id, whether the player could see it and when that was checked.
        std::unordered_map<std::uint32_t, std::pair<bool, std::chrono::steady_clock::time_point>> sight_;
        // What the engine's faction calls said about an actor, by form id, kept briefly: each call walks factions.
        struct ActorFacts {
            bool dead = false, loot = false, hostile = false, vendor = false;
            int reaction = 0;
            std::chrono::steady_clock::time_point until;
        };
        std::unordered_map<std::uint32_t, ActorFacts> actorFacts_;
        nlohmann::json InteriorMarkers();
        nlohmann::json OutdoorDoors(double radius, const nlohmann::json& markers);
        outdoor_door::Inputs doorInputs_;
        std::vector<std::pair<outdoor_door::Door, nlohmann::json>> doors_;
        void Open();
        bool Active() const { return open_ || pipboy_; }
        // Closes whichever map is showing before the game takes over (travel, missions, photo mode).
        void LeaveMap();
        bool ShowWorld(const MapPack* world);
        void PushStatus();
        void PushMapPrefetch(const MapPack& w);
        void PushWorld(const MapPack& w);
        void PushPlayer();
        void PushAccent();
        void PushConfig();
        void PushDiscovery();
        void PushWaypoint();
        // Indoors: the floor a marker at that height is on, for dimming the other floors'.
        void TagFloor(nlohmann::json& marker, float z) const;
        void PushPins();
        void PushTrail();
        void PushFog();
        void PushEnemyLevels();
        void PushMapPreferences();
        void PushNukeTargeting();
        RE::TESWorldSpace* NukeSelectionWorld() const;
        void PushMapOverlays();
        void PushLiveMarkers();
        nlohmann::json EnumerateActivities(nlohmann::json& markers);
        void AppendPowerArmor(nlohmann::json& markers);
        nlohmann::json AppendObjectiveAreas(nlohmann::json& entries, nlohmann::json& markers);
        nlohmann::json EnumerateNearbyActors();
        // B21_Teams members far from the player too, and the team portrait on those already listed.
        void AppendTeam(nlohmann::json& markers);
        // Fallout 4's caravan traders at any distance on the full-screen map, when the player turned them on.
        void AppendTravelingVendors(nlohmann::json& markers);

        // Frame uses the precomputed affine, Mnam builds one from the worldspace's WORLD_MAP_DATA cell box, Survey
        // uses the survey transform.
        bool ResolveTransform(const MapPack* w);

        // Affine-mode packs only.
        nlohmann::json EnumerateMarkers(const MapPack& w);
        nlohmann::json EnumerateWorkshops();
        nlohmann::json EnumerateSupplyLines(const nlohmann::json& workshops);

        void WorldToPx(double wx, double wy, double& px, double& py) const;
        void PxToWorld(double px, double py, double& wx, double& wy) const;

        std::atomic_bool open_{false};
        bool            pipboy_{false};
        const RE::TESWorldSpace* waypointWorld_{nullptr};  // where the game's own custom marker was last put
        const MapPack*  trailWorld_{nullptr};
        const MapPack*  fogWorld_{nullptr};
        std::uint64_t fogRevision_{};
        std::uint64_t   trailRevision_{0};
        bool            gamepadInput_{false};
        bool            fastTravelAllowedAtOpen_{false};
        std::uint32_t   nukeTargetState_{0};
        std::uint32_t   nukeTargetWorld_{0};
        float           nukeTargetRadius_{0.0F};
        float           nukeTargetWorldX_{0.0F};
        float           nukeTargetWorldY_{0.0F};
        const MapPack*  world_{nullptr};
        maptf::Affine   affine_{};  // unused for Survey
        bool            surveyActive_{false};
        std::string     lastActivities_;
        std::string     lastActors_;
        struct DiscoveryRow {
            std::uint32_t id;
            int state, cleared;  // cleared -1: not a clearable location
            bool operator==(const DiscoveryRow&) const = default;
        };
        std::vector<DiscoveryRow> lastDiscovery_;
        std::set<std::uint32_t> activityQuests_;
        std::unordered_map<std::uint32_t, std::string> nukeMapData_;
        std::unordered_map<std::uint32_t, std::pair<std::uint32_t, std::string>> eventMapData_;
        std::string enemyLevels_{"off"};
        bool paidTravel_{false};
        double travelCostMultiplier_{1.0};
        bool opensPipboy_{false};
        bool opensStandardPipboy_{false};
        bool glanceHold_{false};
        bool pausesGame_{true};
        std::uint64_t travelSession_{};
        travel_cost::Confirmation travelConfirmation_;
        bool respawnActive_{false}, respawnOpenedMap_{false};
        std::uint32_t respawnSequence_{0};
        fusionframework::tales_map::ReplyFn respawnReply_{nullptr};
        void ReplyRespawn(const char* op, const char* operation, std::optional<std::uint32_t> id = {});
        routes::PickSession pick_;
        bool pickOpenedMap_{false};
        // An empty `picked` answers with a cancel.
        void EndDestinationPick(const std::string& picked, bool closeMap);
        // Already drawn as the native location they sit on, so the live list leaves them out.
        std::set<std::string> mergedDynamic_;
    };
}
