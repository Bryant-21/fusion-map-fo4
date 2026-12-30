#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/MapClient.h"

#include "fusionframework/Config.h"
#include "fusionui/Kit.h"
#include "fusionui/Paths.h"
#include "map/view/MapScale.h"
#include "map/view/MarkerIconKey.h"
#include "ui/NativeDispatch.h"
#include "ui/UiText.h"
#include "ui/Views.h"
#include "ui/Theme.h"
#include "fusionui/GameStyle.h"
#include "map/view/Palette.h"
#include "map/TerrainRuntime.h"
#include "map/RealisticMap.h"
#ifndef FUSIONMAP_PREVIEW
#include "fusionframework/PipboyModels.h"
#include "fusionframework/PluginToml.h"
#include "fusionframework/WorldStyle.h"
#include "map/GameFiles.h"
#include "map/MapBridge.h"
#include "map/MapPackLoader.h"
#include "map/InteriorMap.h"
#endif

#include <imgui.h>
#include <spdlog/spdlog.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>

namespace fo76mm::ui {
    namespace {
        // The Pip-Boy map's texture is laid out as if the screen were this tall.
        constexpr float kPipboyLayoutHeight = 620.0F;

#ifdef FUSIONMAP_PREVIEW
        std::string& PreviewStyle() {
            static std::string style;
            return style;
        }
#endif

        // The shared Fusion style (FusionUI.toml [Style]), as FusionHUD's Client::PrepareAppearance applies it: the theme
        // stores are process-wide, so the map sets them before it draws or inherits the last client's. The Pip-Boy view
        // keeps the fo76 look in white ink: the game tints its texture. The hosted settings page keeps the window's
        // own theme.
        void ApplyStyle(MapClient::View view) {
            namespace fo76 = fusionui::fo76::theme;
            namespace theme = fusionui::modern::theme;
            auto choice = fusionui::gamestyle::Saved();
            std::string pipboyStyle;
            std::string_view worldStyle;
#ifdef FUSIONMAP_PREVIEW
            if (!PreviewStyle().empty()) choice.style = PreviewStyle();
#else
            pipboyStyle = fusionframework::pipboy::FittedModel().style;
            worldStyle = fusionframework::world::Style();
#endif
            const auto style = fusionui::gamestyle::Resolve(choice, pipboyStyle, {}, worldStyle);
            const bool pipboy = view == MapClient::View::Pipboy;
            const auto family = pipboy ? theme::Family::Fallout76 : style.family;
            fo76::SetScheme(!pipboy && family == theme::Family::Fallout76 ? style.scheme : fo76::ColorScheme::Hud);
            fo76::SetHighlight(pipboy ? 0 : style.highlight);
            if (view == MapClient::View::Settings) return;
            fusionui::gamestyle::SetLondonType(style.london);
            theme::SetAppearanceClient("FusionMap", {.family = family});
            if (auto appearance = theme::CurrentAppearance(); appearance.family != family) {
                appearance.family = family;
                theme::SetAppearance(appearance, false);
            }
        }

        // FusionUI.toml [Style] sColorblind picks the marker palette, shared with Fusion HUD and Fusion Settings. While it
        // was never saved, the map's own older choice is carried over once.
        void ShareColorblind(MapState& model) {
            auto saved = fusionui::colorblind::Saved();
            const auto& own = model.preferences->colorblindPalette;
            if (saved.empty()) {
                if (own == "off") return;
                fusionui::colorblind::Save(saved = own);
            }
            const std::string shared = view::FindColorblindPalette(saved) ? saved : "off";
            if (own == shared) return;
            auto preferences = *model.preferences;
            preferences.colorblindPalette = shared;
            model.preferences = std::make_shared<PreferencesState>(std::move(preferences));
        }
    }

#ifdef FUSIONMAP_PREVIEW
    void SetPreviewStyle(std::string style) { PreviewStyle() = std::move(style); }
#endif

    MapClient& MapClient::Get() {
        // Leaked: at exit the graphics driver may be gone before this DLL's statics release their textures.
        static auto* client = new MapClient;
        return *client;
    }

    MapClient& MapClient::Settings() {
        static auto* client = new MapClient{View::Settings};
        return *client;
    }

    MapClient& MapClient::Minimap() {
        static auto* client = new MapClient{View::Minimap};
        return *client;
    }

    void MapClient::OnFocusChanged(bool focused) {
        if (focused && view_ == View::Settings) Native("fullScreenMapRefreshSettings");
    }

    void MapClient::DrawSettingsNavigation(const fusionui::FrameContext&) {
        if (view_ == View::Settings) DrawMapSettingsNavigation(*this);
    }

    void MapClient::OnContextCreated(const fusionui::FrameContext& frame) {
        device_ = frame.d3d;
        const auto mapAtlas = fusionui::AssetDir() / "icons/map.json";
        fusionui::icons::RegisterPack(mapAtlas);
        fusionui::icons::Load(device_);
        if (view_ == View::Settings) return;
        if (!std::filesystem::is_regular_file(mapAtlas) || !fusionui::icons::HasArt("fo4_POI"))
            spdlog::warn("map: map icon pack missing at {}", fusionframework::config::Utf8(mapAtlas));
    }

    void MapClient::OnDeviceLost() {
#ifndef FUSIONMAP_PREVIEW
        interior::Invalidate();
#endif
        interiorTexture_.Release();
        realisticTexture_.Release();
        CountryTiles::Get().Release();
        for (auto& [_, texture] : textures_) texture.Release();
        textures_.clear();
        regionTerrain_.clear();
        for (auto& [_, portrait] : teamPortraits_) portrait.second.Release();
        teamPortraits_.clear();
        fusionui::icons::ReleaseDeviceObjects();
        packAtlas_.Release();
        packAtlasId_.clear();
        for (auto& texture : state_.galleryThumbs.TakeAll()) texture.Release();
        state_.galleryViewer.Release();
        state_.fogTexture.Release();
        state_.questArtTexture.Release();
        state_.seenFog.reset();
        state_.galleryPending.clear();
        device_ = nullptr;
    }

    void MapClient::UsePackAtlas(const std::string& packId, std::string_view sourcePlugin) {
        markerPrefix_ = fusionui::map_markers::PrefixForPlugin(sourcePlugin);
        if (packId == packAtlasId_ || !device_) return;
        packAtlasId_ = packId;
        packAtlas_.Release();
        const auto file = fusionui::PluginAssetDir() / "maps" / std::u8string(packId.begin(), packId.end()) / "icons" / "atlas.json";
        if (std::filesystem::exists(file) && !packAtlas_.Load(device_, file))
            spdlog::warn("map: pack icon atlas unreadable at {}", fusionframework::config::Utf8(file));
    }

    std::string MapClient::MarkerKey(std::string_view symbol) const {
        // Quest markers follow the UI style, not the world's game.
        if (symbol.starts_with("fo4_Quest")) return std::string(symbol);
        if (symbol == "fo4_PowerArmor") {
            using fusionui::modern::theme::Family;
            switch (theme::Look()) {
            case Family::Fallout76: return "fo76_PowerArmor";
            case Family::Skyrim: return "skyrim.tales.pa";
            case Family::Fallout3:
            case Family::NewVegas: return "fo3.tales.pa";
            default: return std::string(symbol);
            }
        }
        return fusionui::map_markers::IconKey(markerPrefix_, symbol, fusionui::icons::HasArt);
    }

    bool MapClient::DrawMarkerIcon(ImDrawList* list, std::string_view symbol, ImVec2 center, float size,
                                   const fusionui::Palette4& palette, float alpha) const {
        const auto preferred = MarkerKey(symbol);
        if (preferred != symbol && fusionui::icons::Draw(list, preferred, center, size, palette, alpha)) return true;
        return packAtlas_.Draw(list, symbol, center, size, palette, alpha) || fusionui::icons::Draw(list, symbol, center, size, palette, alpha);
    }

    const fusionui::Texture* MapClient::RealisticTexture(topo::Bounds& bounds) {
        realisticStatus_.clear();
        if (!model_.world || model_.world->image.starts_with("interior:")) return nullptr;
        const auto& world = *model_.world;
        const auto image = realistic::RequestWorld({world.worldspace, world.scenePlugin, world.sceneObject, world.worldBounds});
        realisticStatus_ = image->status;
        if (image->path.empty()) {
            realisticTexture_.Release();
            return nullptr;
        }
        const auto* texture = realisticTexture_.Get(device_, image->path, image->signature);
        if (!texture) {
            realisticStatus_ = realisticTexture_.Loading() ? i18n::Text("Loading the Realistic map...")
                                                           : i18n::Text("The cached worldspace image could not be loaded.");
            return nullptr;
        }
        bounds = image->bounds;
        return texture;
    }

    const topo::Terrain* MapClient::RegionTerrain(const WorldState::MapRef& map) {
        if (!map.terrain.bounds.Valid() || !topo::RuntimeConfigured()) return nullptr;
        if (const auto it = regionTerrain_.find(map.id); it != regionTerrain_.end()) return &it->second;
        auto request = map.terrain;
        request.overview = true;
        const auto data = topo::RequestTerrain(request);
        if (!data || !data->error.empty()) return nullptr;
        auto texture = UploadRgba(data->terrain.width, data->terrain.height, data->rgba.data());
        if (!texture) return nullptr;
        auto& terrain = regionTerrain_[map.id] = data->terrain;
        terrain.image = "region-terrain/" + map.id;
        textures_.emplace(terrain.image, std::move(texture));
        return &terrain;
    }

    const topo::Terrain* MapClient::Topography() {
        terrainStatus_.clear();
        if (!model_.world || !model_.world->worldBounds.Valid()) {
            terrainStatus_ = i18n::Text("Terrain coordinates are unavailable for this map.");
            return nullptr;
        }
        const auto key = topo::CacheKey(model_.world->worldspace);
        if (key.empty()) return nullptr;
        if (topo::RuntimeConfigured()) {
            const auto& world = *model_.world;
            const topo::Request request{world.worldspace, world.terrainPlugin, world.terrainObject, world.worldBounds};
            if (terrainWorld_ != key) {
                if (terrain_) {
                    if (const auto old = textures_.find(terrain_->image); old != textures_.end()) {
                        old->second.Release();
                        textures_.erase(old);
                    }
                }
                terrainWorld_ = key;
                terrain_.reset();
            }
            const auto data = topo::RequestTerrain(request);
            if (!data) {
                terrainStatus_ = i18n::Format("Preparing terrain for {}... {}%", world.title, topo::TerrainProgress());
                return nullptr;
            }
            if (!data->error.empty()) { terrainStatus_ = data->error; return nullptr; }
            const auto image = "runtime-terrain/" + key;
            if (!textures_.contains(image)) {
                auto texture = UploadRgba(data->terrain.width, data->terrain.height, data->rgba.data());
                if (!texture) { terrainStatus_ = i18n::Text("The terrain texture could not be created."); return nullptr; }
                textures_.emplace(image, std::move(texture));
                terrain_ = data->terrain;
                terrain_->image = image;
            }
            return terrain_ ? &*terrain_ : nullptr;
        }
        if (terrainWorld_ != key) {
            terrainWorld_ = key;
            terrain_.reset();
            const auto path = fusionui::PluginAssetDir() / "terrain" / key / "terrain.json";
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (file && file.tellg() > 0 && file.tellg() <= 262144) {
                std::string text(static_cast<std::size_t>(file.tellg()), '\0');
                file.seekg(0);
                file.read(text.data(), static_cast<std::streamsize>(text.size()));
                if (file) terrain_ = topo::ParseTerrain(text, key);
            }
        }
        if (!terrain_) { terrainStatus_ = i18n::Text("No terrain fixture is loaded in this preview."); return nullptr; }
        const auto* texture = MapTexture(terrain_->image, false);
        return texture && texture->width == terrain_->width && texture->height == terrain_->height ? &*terrain_ : nullptr;
    }

    const fusionui::Texture* MapClient::MapTexture(const std::string& imageRel, bool required) {
#ifndef FUSIONMAP_PREVIEW
        if (imageRel.starts_with("interior:")) {
            interiorTexture_.Release();
            interiorTexture_ = interior::AcquireTexture(static_cast<std::uint32_t>(std::stoul(imageRel.substr(9))));
            return interiorTexture_ ? &interiorTexture_ : nullptr;
        }
#endif
        if (const auto it = textures_.find(imageRel); it != textures_.end()) return it->second ? &it->second : nullptr;
        std::optional<fusionui::Texture> texture;
        std::string source = imageRel;
#ifndef FUSIONMAP_PREVIEW
        if (imageRel.starts_with(MapPackLoader::kGameFilePrefix)) {
            source = imageRel.substr(MapPackLoader::kGameFilePrefix.size());
            const auto bytes = gamefiles::Read(source);
            texture = fusionui::LoadDds(device_, std::span<const std::byte>(bytes));
            if (!texture) {
                // A map replacer's loose file in a layout FusionUI cannot read: the game's own archived image instead.
                const auto archived = gamefiles::ReadArchived(source);
                if (!archived.empty() && archived != bytes) {
                    texture = fusionui::LoadDds(device_, std::span<const std::byte>(archived));
                    if (texture) spdlog::warn("map: cannot read the loose {}; showing the archived copy", source);
                }
            }
            if (!texture && bytes.size() >= 128) {
                const auto at = [&](std::size_t offset) {
                    std::uint32_t value = 0;
                    std::memcpy(&value, bytes.data() + offset, 4);
                    return value;
                };
                const auto fourcc = at(84);
                spdlog::warn("map: {} is {} bytes, {}x{}, header flags {:#x}, mips {}, pixel flags {:#x}, fourcc {:#x}, bits {}, "
                             "masks {:#x}/{:#x}/{:#x}/{:#x}, dxgi {}", source, bytes.size(), at(16), at(12), at(8), at(28), at(80),
                             fourcc, at(88), at(92), at(96), at(100), at(104), fourcc == 0x30315844 && bytes.size() >= 148 ? at(128) : 0);
            }
        } else
#endif
        {
            const auto path = fusionui::PluginAssetDir() / std::u8string(imageRel.begin(), imageRel.end());
            source = fusionframework::config::Utf8(path);
            texture = path.extension() == ".dds" ? fusionui::LoadDds(device_, path) : fusionui::LoadImageFile(device_, path);
        }
        if (!texture && required) spdlog::warn("map: cannot load {}", source);
        auto& slot = textures_[imageRel];
        slot = texture.value_or(fusionui::Texture{});
        return slot ? &slot : nullptr;
    }

    const fusionui::Texture* MapClient::ExteriorTexture(interior::Surface& captured) {
#ifndef FUSIONMAP_PREVIEW
        interiorTexture_.Release();
        interiorTexture_ = interior::AcquireExterior(captured);
        return interiorTexture_ ? &interiorTexture_ : nullptr;
#else
        (void)captured;
        return nullptr;
#endif
    }

    fusionui::Texture MapClient::UploadRgba(int width, int height, const std::uint8_t* rgba) {
        if (!device_) return {};
        return fusionui::CreateRgbaTexture(device_, width, height, rgba).value_or(fusionui::Texture{});
    }

    const fusionui::Texture* MapClient::TeamPortraitTexture(std::uint32_t formID) {
        constexpr int kSide = 128;
        auto& [revision, texture] = teamPortraits_[formID];
        if (fo76mm::ui::TeamPortrait(formID, nullptr) != revision) {
            texture.Release();
            std::vector<std::uint8_t> rgba(kSide * kSide * 4);
            revision = fo76mm::ui::TeamPortrait(formID, rgba.data());
            if (revision) texture = UploadRgba(kSide, kSide, rgba.data());
            if (!texture) revision = 0;
        }
        return texture ? &texture : nullptr;
    }

    void MapClient::Draw(const fusionui::FrameContext& frame) {
        const fusionui::uicolors::AllAutomatic plain(view_ == View::Pipboy);
        ApplyStyle(view_);
        // sColorScheme starfield: Starfield's white replaces the HUD colour, as in every Fusion style.
        const ImU32 mainInk = fusionui::uicolors::Picked(fusionui::uicolors::Role::Main);
        const bool starfieldInk = fusionui::gamestyle::StarfieldScheme(fusionui::gamestyle::Saved().colorScheme);
        if (view_ == View::Minimap || view_ == View::Glance) {
            model_ = MapModel::Hud().Snapshot();
            ShareColorblind(model_);
            if (starfieldInk) model_.hudColor = IM_COL32_WHITE;
            if (mainInk) model_.hudColor = mainInk;
            if (view_ == View::Glance) DrawGlance(*this, frame);
            else DrawMinimap(*this, frame);
            return;
        }
        model_ = MapModel::Get().Snapshot();
        ShareColorblind(model_);
        if (starfieldInk) model_.hudColor = IM_COL32_WHITE;
        if (mainInk) model_.hudColor = mainInk;
        if (state_.movingMinimap) {
            DrawMinimapPlacement(*this, frame, view_ == View::Settings);
            return;
        }
        if (view_ == View::Settings) {
            DrawMapSettings(*this, frame);
            return;
        }
#ifndef FUSIONMAP_PREVIEW
        if (view_ == View::Map && !MapBridge::Get().IsOpen()) return;
#endif
        if (model_.interiorView && view_ == View::Map) {
            RequestHudUpdate(state_);
            model_.UseInteriorSurface(MapModel::Hud().Snapshot());
        }
        const bool pipboy = view_ == View::Pipboy;
        // The Pip-Boy screen shows the texture at about half size and tints it with the player's colour, so
        // its map is laid out larger and in white, like the stock Pip-Boy art.
        const float base = view::MapUiScale(fusionui::common::UiScale());
        const float scale = view::InterfaceScale(base, static_cast<float>(model_.preferences->interfaceScale),
            static_cast<float>(model_.preferences->textScale) * style::FontScale(theme::Look()), frame.width, frame.height);
        state_.interfaceScale = pipboy ? 1.0F : scale / base;
        fusionui::common::SetUiScale(pipboy ? frame.height / kPipboyLayoutHeight : scale);
        // The map's own UI colour (the HUD colour by default) is the colour the scheme's inks are taken from;
        // kit::Accent() is the highlight ink: titles and selections.
        fusionui::common::SetHudColor(pipboy ? IM_COL32_WHITE : view::ResolveColor(model_.preferences->uiColor, model_.hudColor, model_.accent));
        fusionui::kit::SetAccent(theme::Gold());
        auto* colors = ImGui::GetStyle().Colors;
        // Set by the runtime, which does not know this screen keeps its own.
        if (pipboy) colors[ImGuiCol_WindowBg] = colors[ImGuiCol_PopupBg] = ImGui::ColorConvertU32ToFloat4(theme::Panel);
        colors[ImGuiCol_Text] = ImGui::ColorConvertU32ToFloat4(theme::Ink());
        colors[ImGuiCol_Border] = colors[ImGuiCol_Separator] = colors[ImGuiCol_ScrollbarGrab] =
            ImGui::ColorConvertU32ToFloat4(theme::Edge());
        colors[ImGuiCol_FrameBg] = ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent(1.0F, 26));
        colors[ImGuiCol_FrameBgHovered] = colors[ImGuiCol_FrameBgActive] =
            ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent(1.0F, 51));
        colors[ImGuiCol_HeaderHovered] = colors[ImGuiCol_ButtonHovered] =
            ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent(1.0F, 85));
        colors[ImGuiCol_HeaderActive] = colors[ImGuiCol_ButtonActive] =
            ImGui::ColorConvertU32ToFloat4(fusionui::kit::Accent(1.0F, 110));
        const int overlaysBefore = OpenOverlays(state_);
        // The Pip-Boy keeps the game's cursor, which a controller's left stick moves.
        if (pipboy) UpdatePipboyInput(*this, frame);
        else if (frame.focused) UpdatePadInput(*this, frame);  // unfocused: another window is open over the map
        DrawCanvas(*this, frame);
        if (!pipboy) {
            DrawRespawn(*this, frame);
            DrawDestinationPick(*this, frame);
        }
        DrawChrome(*this, frame);
        DrawOptions(*this, frame);
        DrawActivities(*this, frame);
        DrawNuke(*this, frame);
        DrawSearch(*this, frame);
        DrawLocations(*this, frame);
        DrawPins(*this, frame);
        DrawTravel(*this, frame);
        DrawMarkerMenu(*this, frame);
        DrawMissions(*this, frame);
        DrawGallery(*this, frame);
        HandleShortcuts(*this, frame, overlaysBefore);
        if (pipboy) {
            PublishPipboyInput(*this);
            return;
        }
        // Over every map window, under the cursor.
        fusionui::kit::DrawCrtEffect(ImGui::GetForegroundDrawList(), {0, 0}, {frame.width, frame.height},
                                  {model_.config->crt, model_.config->crtCurve, model_.config->crtFlicker});
        if (model_.config->scanlines) {
            const float spacing = std::max(2.0F, std::floor(frame.height / 360.0F));
            const float thickness = std::max(1.0F, std::floor(spacing / 3.0F));
            auto* list = ImGui::GetForegroundDrawList();
            for (float y = 0; y < frame.height; y += spacing)
                list->AddRectFilled({0, y}, {frame.width, std::min(y + thickness, frame.height)}, IM_COL32(0, 0, 0, 48));
        }
        if (frame.focused) DrawCursor(*this, frame);
    }
}
