#pragma once

#include "fusionui/Texture.h"
#include "map/BakedMarkers.h"
#include "map/MapModel.h"
#include "map/MarkerList.h"
#include "map/view/LiveCamera.h"
#include "map/view/Lru.h"
#include "map/view/Markers.h"
#include "map/view/Minimap.h"
#include "map/view/QuestPreview.h"
#include "map/view/Trail.h"
#include "map/view/ViewTransform.h"

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fo76mm::ui {
    using Clock = std::chrono::steady_clock;

    // Render thread only.
    struct UiState {
        view::View view;
        bool haveCentered = false;
        float interfaceScale = 1.0F;  // the Interface scale setting as far as it fits this screen
        float footerFit = 1.0F;  // the bottom bar's shrink to fit a narrow screen (style::FooterFit)
        // Live map: the world camera's projection while the game draws the world under the map (view.live points here).
        view::LiveProjection liveProjection;
        bool liveExpected = false, liveEntered = false;   // the map just opened and is going live; the world is in map mode
        double liveGround = 0;                  // eased ground height under the screen centre
        const WorldState* liveGroundWorld = nullptr;
        double countryScale = 0;                // the country's zoom, kept while the game runs; its centre is the player
        bool regions = false;                   // the Regions window is open
        double regionsX = 0, regionsY = 0, regionsScale = 0;  // its centre in atlas cells, and pixels to a cell

        std::shared_ptr<const WorldState> world;             // the world the state below belongs to
        std::shared_ptr<const std::vector<Pin>> pins;
        std::shared_ptr<const ActivitiesState> activities;   // merged into `markers` with the pins
        std::shared_ptr<const LiveMarkersState> liveMarkers;
        std::shared_ptr<const std::vector<view::Marker>> actors;
        LocalMarkers localMarkers;                           // the minimap and the glance, in place of `markers`
        std::vector<BakedMarker> baked;
        std::vector<view::Marker> markers;                   // MergeMarkers(world, baked, pins)
        std::unordered_set<std::string> favorites;
        std::vector<view::Marker> drawn;                     // this frame's grouped, shown markers
        std::optional<std::size_t> hover;                    // index into `drawn`
        std::string hoverId;
        std::unordered_map<std::string, float> markerHover;
        std::shared_ptr<const TrailState> seenTrail;
        std::shared_ptr<const FogState> seenFog;
        std::shared_ptr<const WorldState> fogWorld;
        fusionui::Texture fogTexture;
        view::View trailView;
        view::Viewport trailViewport{};
        std::vector<view::TrailStrip> trailLines;
        bool confirmClearTrail = false;
        bool trailPanel = false, trailPlaying = false, trailReplay = false, trailFilterAll = false, trailDateError = false;
        std::shared_ptr<const TrailState> trailFilterSource;
        std::vector<trail::Point> trailSelection;
        int trailFrom = 0, trailTo = 0, trailRenderedFrom = -1, trailSpeed = 30;
        double trailCursor = 0, trailRenderedTo = -1;
        char trailFromDate[32]{}, trailToDate[32]{};

        bool dragging = false, draggedFar = false;
        // Controller: the left-stick cursor (valid while padCursor) and pad A held as the left mouse button.
        bool padCursor = false, padClick = false, focusBottomBar = false;
        // M / View open the map too, so they close it only after both were seen up since this show.
        // Holding Start opens it as well, so Start toggles Options only once it was seen up.
        bool toggleArmed = false, startArmed = false;
        std::uint64_t armedShow = 0;
        float padX = 0, padY = 0;
        float downX = 0, downY = 0, lastX = 0, lastY = 0;
        std::uint64_t seenShow = 0, seenCenter = 0, seenCenterMarker = 0;
        std::string pendingCenterMarker;  // waits for the marker list the request names
        // Pip-Boy MAP tab, published after each frame: which game buttons the map takes from the Pip-Boy.
        struct PipboyInput {
            bool typing = false;      // every key and character
            bool back = false;        // B / Esc closes a panel instead of the Pip-Boy
            bool navigating = false;  // the D-pad / arrows walk a panel
            bool binding = false;     // a key button waits for a press
        } pipboyInput;

        struct Pulse {
            double px, py;
            Clock::time_point start;
        };
        std::optional<Pulse> pulse;

        char search[128]{};
        std::string searchMode;   // "", "favorites" or "workshops"
        int favoriteIndex = -1, workshopIndex = -1, objectiveIndex = -1;
        // The header records where the search box ends (resultsX, resultsY).
        bool resultsOpen = false, pickResult = false;
        int resultCursor = -1, resultStep = 0;  // highlighted row (-1: none) and pending ↑/↓ presses
        float resultsX = 0, resultsY = 0;

        enum class OptionsPage { Appearance, Layers, Actors, Gameplay, Minimap, Realtime, Journey };
        OptionsPage optionsPage = OptionsPage::Appearance;
        // Fusion Settings > Fusion Map: its sub-pages in the settings sidebar.
        enum class SettingsPage { General, FullMap, PipboyMap, Minimap, Markers, Npcs, Journey, Travel };
        SettingsPage settingsPage = SettingsPage::General;
        bool settingsScrollTop = false;
        bool focusOptions = false, revealOptionsFocus = false;
        bool capturingKey = false;  // a key button waits for its new key: no press is a shortcut
        bool activityPanel = false, pinList = false, options = false;
        bool locationList = false, locationFavorites = false, locationNearest = false, focusLocations = false;
        std::uint64_t locationShow = 0;
        double nextHudUpdate = 0;
        PlayerState minimapPlayer;
        std::unordered_map<std::string, view::minimap::Point> minimapActors;
        bool movingMinimap = false;
        view::minimap::Point minimapPosition{}, minimapGrab{};
        std::string activityMode = "quest";   // "event", "quest" or "workshop"
        bool trackedOnly = false;
        bool workshopOwnedOnly = false, workshopNeedsOnly = false;
        view::WorkshopSort workshopSort = view::WorkshopSort::Shortages;
        std::optional<std::string> selectedActivity;
        bool expandedQuest = false, cardPreview = false;
        struct ActivityAnchor {
            bool list = false;   // the list panel, or the map marker `id`
            std::string id;
        };
        std::optional<ActivityAnchor> activityAnchor, previewAnchor;
        view::QuestPreviewTimer preview;
        std::optional<std::string> previewHover;   // activity under the pointer last frame
        std::unordered_map<std::string, std::string> questTargets;
        std::uint64_t seenActivities = 0, activityShow = 0;
        bool focusCard = false, focusPanel = false;   // a controller opened them: focus the first control
        std::optional<std::pair<std::string, Clock::time_point>> trackPending;   // "Updating..." until then
        Clock::time_point activitiesAt{}, nextActivityRefresh{};
        // The expanded card's Vault Boy: the movie asked for, the one playing and its current frame.
        std::string questArtAsked;
        Clock::time_point questArtRetry{}, questArtStart{};
        std::shared_ptr<const swf::Movie> questArtMovie;
        fusionui::Texture questArtTexture;
        std::uint32_t questArtTick = 0;
        bool questArtTinted = false;
        // This world's location icon style (setWorld marker_*), changed live by the icon settings.
        double markerScale = 0.75;
        std::string markerColor, markerColorSet;
        bool markerColorize = false;
        bool pickerDirty = false;
        bool iconColorDirty = false;  // an icon color dragged in the picker, saved once the mouse is up
        bool uiColorDirty = false;

        // A left click is a release without a drag; the canvas records it, the menu code consumes it.
        struct Click {
            float x, y;
            bool twice;
        };
        bool downTwice = false;
        std::optional<Click> click;

        struct MenuItem {
            std::string label;
            bool enabled = true;
            std::function<void()> action;
            bool travel = false;
        };
        struct Menu {
            std::string title;
            float x = 0, y = 0;
            std::vector<MenuItem> items;
            bool appearing = true;
            std::uint32_t travelRequest = 0;
        };
        std::optional<Menu> menu;

        // The game only reports the waypoint on open; placing or clearing it updates this copy.
        WaypointState waypoint;
        std::shared_ptr<const WaypointState> seenWaypoint;

        // The paid-travel dialog and the request sequence shared with free travel.
        struct Travel {
            std::string id, world, destination;
            bool ftAll = false, interior = false;
            std::uint32_t request = 0;
            std::string quote;
            std::shared_ptr<const TravelQuote> shown;  // the quote or error on screen
            bool accepting = false, focus = true;
        };
        std::optional<Travel> travel;
        std::uint32_t travelSequence = 0;
        std::shared_ptr<const TravelQuote> seenQuote;

        struct PinEdit {
            std::uint32_t id = 0;
            std::string world, category = "note", error;
            double px = 0, py = 0;
            char name[97]{};
            bool focusName = true;
        };
        std::optional<PinEdit> pinEdit;
        std::uint64_t seenPinResults = 0;

        std::string notice;
        Clock::time_point noticeUntil{};

        // The World Activity box: keyboard and mouse users see the first rows until ↑ expands it (↓ collapses).
        bool activityCompact = false;
        // Keyboard nav was already walking a panel before this frame's key press (see HandleShortcuts).
        bool navWalking = false;
        bool popupOpenLastFrame = false;

        // "dailyOps" / "expeditions" while open; the Expedition flow walks locations -> districts -> stories.
        std::string missionKind;
        int missionChoice = 0;
        std::string expeditionPage = "locations", expeditionLocation, expeditionDistrict;
        bool focusMissions = false;


        // Thumbnails arrive one at a time and live as GPU textures, so the owner releases them on the render thread
        // (evicted ones, and all of them on device loss).
        bool galleryAvailable = false, galleryOpen = false, focusViewer = false;
        std::string galleryFocus;                // the card to focus once the grid can take focus
        std::optional<PhotoInfo> galleryPhoto;   // the full-screen viewer
        std::shared_ptr<const PhotoGalleryState> gallerySeen;
        std::uint64_t galleryOpenedAt = 0, galleryListSeen = 0, galleryShow = 0;
        std::uint32_t galleryViewerRequest = 0;
        std::string galleryPending;              // the thumbnail being decoded
        std::unordered_map<std::string, std::string> galleryErrors;
        view::Lru<std::string, fusionui::Texture> galleryThumbs{48};
        fusionui::Texture galleryViewer;            // galleryPhoto at viewport size, once decoded
        Clock::time_point galleryProbeAt{};

        // Tales respawn: one reply per opening until a notice re-arms it.
        std::uint32_t respawnSeen = 0;
        std::uint64_t respawnNotices = 0;
        bool respawnSent = false, focusRespawn = false;
        std::string respawnNotice;

        struct PickPin {
            std::string world;
            double px = 0, py = 0;
            std::string marker, name;  // empty unless the pin is on a location
        };
        std::shared_ptr<const DestinationPickState> pickSeen;
        std::optional<PickPin> pickPin;
        bool pickSent = false, focusPickConfirm = false;

        // A clicked nuke target waiting for Confirm freezes pan and zoom.
        bool nukeTargeting = false;  // model.nuke->active as of this frame, for the back stack
        std::optional<std::pair<double, double>> nukeCandidate;
        bool focusNukeConfirm = false;
        std::shared_ptr<const OverlaysState> overlaysSeen;

        // Region view save, debounced.
        view::View lastView;
        Clock::time_point viewChanged{};
        bool viewDirty = false;
        std::optional<view::SavedView> lastSaved;
    };
}
