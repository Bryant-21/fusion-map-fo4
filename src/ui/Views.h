#pragma once

#include "fusionui/Settings.h"
#include "fusionui/FusionUI.h"
#include "map/view/Markers.h"
#include "map/view/Palette.h"
#include "map/view/Search.h"
#include "map/view/TravelText.h"
#include "map/view/ViewTransform.h"
#include "ui/UiState.h"

#include <imgui.h>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fo76mm {
    struct MapState;
}

namespace fo76mm::ui {
    class MapClient;
    struct UiState;

    void DrawCanvas(MapClient& client, const fusionui::FrameContext& frame);
    void DrawMinimap(MapClient& client, const fusionui::FrameContext& frame);
    void DrawGlance(MapClient& client, const fusionui::FrameContext& frame);
    void DrawMinimapPlacement(MapClient& client, const fusionui::FrameContext& frame, bool settings);
    void RequestHudUpdate(UiState& state);
    void DrawPlayerIcon(ImDrawList* list, ImVec2 center, double heading, const view::Palette& palette, float scale);
    // `angle` (radians, screen space) points at the off-screen objective.
    void DrawEdgeArrow(ImDrawList* list, ImVec2 at, float angle, ImU32 fill, float scale);
    void DrawEdgeWaypoint(ImDrawList* list, ImVec2 at, float angle, ImU32 fill, float scale);
    ImU32 ObjectiveArrowInk(std::string_view colorblindPalette);
    void DrawEdgeArrowLabel(ImDrawList* list, ImVec2 arrow, const std::string& text, ImU32 color, float scale, ImVec2 min, ImVec2 max);
    void DrawInfestations(MapClient& client, ImDrawList* list, const UiState& state, const MapState& model);
    void SyncTrail(UiState& s, const MapState& model);
    void DrawTrailLine(ImDrawList* list, const std::vector<view::TrailStrip>& strips, view::Rgb color, float scale);
    void DrawTrailControls(MapClient& client, const fusionui::FrameContext& frame);
    void SavePreferences(UiState& s, const PreferencesState& preferences);
    void DrawChrome(MapClient& client, const fusionui::FrameContext& frame);

    view::Viewport ViewportOf(const fusionui::FrameContext& frame);
    void DrawActorIcon(ImDrawList* list, const view::Marker& m, const view::ActorFilters& filters, ImVec2 center, float size,
                       const view::Palette& palette, float alpha = 1.0F);
    // A B21_Teams member's portrait with a thin outline; false when the marker has none (it takes the actor icon).
    bool DrawTeamPortrait(MapClient& client, ImDrawList* list, const view::Marker& m, ImVec2 center, float size, float alpha = 1.0F);
    // Pins and activity/quest shapes; other symbols come from the icon atlas.
    bool DrawBuiltinIcon(ImDrawList* list, std::string_view sym, ImVec2 center, float size, float alpha = 1.0F,
                         std::string_view colorblindPalette = "off", bool tracked = true, bool mainQuest = false);
    view::VisibilityContext MakeVisibility(const UiState& s, const MapState& model);
    view::GameClock MakeClock(const MapState& model);
    void CenterAndPulse(UiState& s, const view::Marker& m, view::Viewport vp);
    std::vector<const view::Marker*> LocationGroup(const UiState& s, const MapState& model, std::string_view mode);
    bool IsFavorite(const UiState& s, const view::Marker& m);
    void ShowNotice(UiState& s, std::string text);
    view::PaletteContext MakePaletteContext(const UiState& s, const MapState& model);
    std::uint32_t PinIdOf(const view::Marker& pin);
    // Native workshop entries plus unlinked workshop markers, owned or discovered ones only.
    struct RegionWorkshop {
        view::Activity entry;
        std::string markerId;
        bool discovered = false;
        std::optional<bool> owned;
        std::optional<double> travelMin;
        const WorldState::Workshop* source = nullptr;  // null for a map marker the game sent no workshop data for
    };
    std::vector<RegionWorkshop> RegionWorkshops(const UiState& s, const MapState& model);
    const RegionWorkshop* WorkshopForMarker(const view::Marker& m, const std::vector<RegionWorkshop>& workshops);
    void DrawWorkshopStats(const UiState& s, const MapState& model, const RegionWorkshop& workshop, float px);
    void DrawWorkshopOverview(MapClient& client, const fusionui::FrameContext& frame);

    void ToggleLocations(UiState& s, bool focus);  // focus: the keyboard or a controller opened it
    void DrawLocations(MapClient& client, const fusionui::FrameContext& frame);

    void DrawSearch(MapClient& client, const fusionui::FrameContext& frame);
    void DrawEnemyLevels(ImDrawList* list, const UiState& s, const MapState& model, view::Viewport vp);
    float CurrentMarkerSize(const UiState& s, view::Viewport vp);
    bool ValidMapPoint(const UiState& s, double px, double py);

    void OpenLocationMenu(UiState& s, const MapState& model, const view::Marker& m, float x, float y, view::Viewport vp);
    void DrawMarkerMenu(MapClient& client, const fusionui::FrameContext& frame);
    bool WaypointAt(const UiState& s, float x, float y, float scale);
    void AddWaypointAt(UiState& s, double px, double py);
    void ClearWaypoint(UiState& s);
    void ToggleFavorite(UiState& s, const view::Marker& m);

    void TravelTo(UiState& s, const MapState& model, const view::Marker& m, bool interior);
    void DrawTravel(MapClient& client, const fusionui::FrameContext& frame);

    void OpenPinEditor(UiState& s, double px, double py, std::string_view name = {}, std::uint32_t id = 0,
                       std::string_view category = "note");
    void DrawPins(MapClient& client, const fusionui::FrameContext& frame);

    // "up", "down" or "all" (and back) on the full-screen interior map.
    void StepFloor(const MapState& model, const char* step);
    // Picking a nuke target or a destination needs the other worlds' maps even with the switcher off.
    bool WorldSwitcherShown(const MapState& model);
    void CycleWorld(const UiState& s, const MapState& model, int direction);
    // Grows with the text size; panels sit above it.
    float BottomBarHeight();
    void CenterPlayer(UiState& s, const MapState& model, view::Viewport vp);
    void ToggleOptions(UiState& s);

    // Before the views.
    void UpdatePadInput(MapClient& client, const fusionui::FrameContext& frame);
    void UpdatePipboyInput(MapClient& client, const fusionui::FrameContext& frame);
    // After the views.
    void PublishPipboyInput(MapClient& client);
    // After the views.
    void HandleShortcuts(MapClient& client, const fusionui::FrameContext& frame, int overlaysBefore);
    void DrawCursor(MapClient& client, const fusionui::FrameContext& frame);

    void DrawActivities(MapClient& client, const fusionui::FrameContext& frame);

    // ↑ expands the activity panel (opening it if closed), ↓ returns it to the compact list, then closes it.
    void ExpandActivities(UiState& s, bool expand);

    bool OpenMissions(UiState& s, const MapState& model, const std::string& kind);
    void CloseMissions(UiState& s);
    void BackMission(UiState& s);
    std::string DailyOpsRewardStatus(const MapState& model);
    void DrawMissions(MapClient& client, const fusionui::FrameContext& frame);


    // Back leaves the viewer, then the gallery.
    bool OpenGallery(UiState& s, const MapState& model);
    void CloseGallery(UiState& s);
    void BackGallery(UiState& s);
    void DrawGallery(MapClient& client, const fusionui::FrameContext& frame);
    // Tales closes the map and opens Photo Mode.
    void OpenPhotoMode(const UiState& s, const MapState& model);

    void DrawReputation(ImDrawList* list, MapClient& client, ImVec2 bottomRight, float scale);
    // Its height at `scale`; 0 when it will not draw.
    float ReputationHeight(const MapState& model, float scale);

    bool RespawnActive(const MapState& model);
    void CancelRespawn();
    void DrawRespawn(MapClient& client, const fusionui::FrameContext& frame);

    void DrawRoutes(ImDrawList* list, const UiState& s, const MapState& model, const view::Palette& palette, float markerSize);
    bool DestinationPickActive(const MapState& model);
    void CancelDestinationPick();
    void DrawDestinationPick(MapClient& client, const fusionui::FrameContext& frame);

    // A modal panel owns input: the map neither pans nor takes shortcuts under it.
    inline bool ModalOpen(const UiState& s) { return !s.missionKind.empty() || s.galleryOpen; }

    void SyncNuke(UiState& s, const MapState& model);
    void DrawZones(MapClient& client, ImDrawList* list, const UiState& s, const MapState& model, const fusionui::FrameContext& f);
    void DrawNukeIcon(MapClient& client, ImDrawList* list, ImVec2 center, float size, bool inbound);
    void DrawNukeAim(ImDrawList* list, const UiState& s, const MapState& model, const fusionui::FrameContext& f);
    void ChooseNukeTarget(UiState& s, const MapState& model, double px, double py);
    void BackToNukeAim(UiState& s);
    void DrawNuke(MapClient& client, const fusionui::FrameContext& frame);
    // The quest's playable Vault Boy movie, once the game has read it; null with none or while it is switched off.
    std::shared_ptr<const swf::Movie> QuestArtFor(UiState& state, const MapState& model, const std::string& path);
    void DrawQuestArt(MapClient& client, const std::shared_ptr<const swf::Movie>& movie, float width);
    // `targetId` picks the quest target, `anchor` places the card beside a list row or marker.
    void OpenActivity(UiState& s, const MapState& model, const std::string& id, const std::string& targetId,
                      std::optional<UiState::ActivityAnchor> anchor, view::Viewport vp);
    void CloseActivityCard(UiState& s);
    void ToggleActivities(UiState& s, const MapState& model);
    void ToggleWorkshops(UiState& s);
    void SetActivityPanel(UiState& s, bool open);
    const ActivityMarker* AreaAt(const UiState& s, const MapState& model, float x, float y);

    // False when no overlay was open.
    bool CloseTopOverlay(UiState& s);
    int OpenOverlays(const UiState& s);

    void DrawOptions(MapClient& client, const fusionui::FrameContext& frame);
    void DrawMapSettings(MapClient& client, const fusionui::FrameContext& frame);
    // The Fusion Map pages in the Fusion Settings sidebar.
    void DrawMapSettingsNavigation(MapClient& client);
    // Fusion Settings' Reset all for the map page: the same reset as Map Options' button, on the page's next frame.
    void RequestSettingsReset();
    // For the search of Fusion Settings.
    std::vector<fusionui::SettingsEntry> SettingsIndex();
}
