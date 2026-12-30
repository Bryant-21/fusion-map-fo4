#pragma once

#include "fusionui/FusionUI.h"
#include "fusionui/IconAtlas.h"
#include "fusionui/Icons.h"
#include "fusionui/Texture.h"
#include "map/MapModel.h"
#include "map/InteriorMap.h"
#include "ui/CountryTiles.h"
#include "ui/WorldTexture.h"
#include "ui/UiState.h"

#include <string>
#include <unordered_map>

namespace fo76mm::ui {
    // Drawn by FusionUI on the render thread from MapModel snapshots.
    class MapClient : public fusionui::Client {
    public:
        // Pipboy: the map on the Pip-Boy's MAP tab, drawn into its world-map texture (map/PipboyMap.cpp).
        // Glance: the local map on the Pip-Boy screen while the arm is raised (map/RealtimePipboy.cpp).
        enum class View { Map, Pipboy, Settings, Minimap, Glance };
        explicit MapClient(View view = View::Map) : view_(view) { state_.focusOptions = view == View::Settings; }
        static MapClient& Get();
        static MapClient& Settings();
        static MapClient& Minimap();

        void Draw(const fusionui::FrameContext& frame) override;
        void OnContextCreated(const fusionui::FrameContext& frame) override;
        void OnDeviceLost() override;
        void OnFocusChanged(bool focused) override;
        void DrawSettingsNavigation(const fusionui::FrameContext& frame) override;

        UiState& State() { return state_; }
        bool IsPipboy() const { return view_ == View::Pipboy; }
        const MapState& Model() const { return model_; }
        // Loads on first use and caches misses; null if missing or unreadable. `required` logs a miss.
        const fusionui::Texture* MapTexture(const std::string& imageRel, bool required = true);
        const fusionui::Texture* ExteriorTexture(interior::Surface& captured);
        const fusionui::Texture* RealisticTexture(topo::Bounds& bounds);
        const std::string& RealisticStatus() const { return realisticStatus_; }
        const topo::Terrain* Topography();
        const topo::Terrain* RegionTerrain(const WorldState::MapRef& map);
        void VisitCountry(const country::Rect& area, double pixelsPerCell, const CountryTiles::Draw& draw) {
            CountryTiles::Get().Visit(device_, area, pixelsPerCell, draw);
        }
        const std::string& TerrainStatus() const { return terrainStatus_; }
        // A map pack may carry its own icons (maps/<id>/icons/atlas.json; BACUP writes one for Appalachia). Marker
        // icons come from it first, then from fusionui's map icon pack (fusionui::icons).
        // sourcePlugin (the worldspace's own file) picks the game's marker set (fusionui/MapMarkerKeys.h).
        void UsePackAtlas(const std::string& packId, std::string_view sourcePlugin);
        // The icon drawn for a marker symbol: the source game's art for its type, else the symbol.
        std::string MarkerKey(std::string_view symbol) const;
        bool DrawMarkerIcon(ImDrawList* list, std::string_view symbol, ImVec2 center, float size,
                            const fusionui::Palette4& palette, float alpha = 1.0F) const;
        // A texture the caller owns and releases; empty without a device.
        fusionui::Texture UploadRgba(int width, int height, const std::uint8_t* rgba);
        // A B21_Teams member's portrait (TeamPortrait), uploaded again when it changes; null while it has none.
        const fusionui::Texture* TeamPortraitTexture(std::uint32_t formID);

    private:
        View view_;
        UiState state_;
        MapState model_;
        fusionui::IconAtlas packAtlas_;
        std::string packAtlasId_;
        std::string_view markerPrefix_ = "fo4_";
        std::unordered_map<std::string, fusionui::Texture> textures_;
        std::unordered_map<std::uint32_t, std::pair<std::uint64_t, fusionui::Texture>> teamPortraits_;
        std::string terrainWorld_;
        std::string terrainStatus_;
        std::optional<topo::Terrain> terrain_;
        std::unordered_map<std::string, topo::Terrain> regionTerrain_;
        ID3D11Device* device_{};
        fusionui::Texture interiorTexture_;
        WorldTexture realisticTexture_;
        std::string realisticStatus_;
    };
}
