#include "pch.h"
#include "map/LiveMap.h"

#include "Config.h"
#include "GameIDs.h"
#include "map/MapBridge.h"
#include "fusionui/Tasks.h"
#include "fusionui/fo4/MenuRefs.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <format>
#include <mutex>
#include <numbers>

// <Windows.h> (pch.h) defines near and far as empty macros; NiFrustum names its clip planes that.
#undef near
#undef far

namespace fo76mm::live {
    namespace {
        constexpr auto kLodTimeout = std::chrono::seconds(3);
        constexpr auto kExpectTimeout = std::chrono::seconds(1);   // a slower start shows the drawn map meanwhile

        struct Pending {
            std::string pack;
            std::optional<view::LivePose> pose;
        };

        // Shared with the render thread.
        std::mutex mutex;
        std::shared_ptr<const Lens> current;
        std::optional<Pending> pending;
        std::string expected;
        std::chrono::steady_clock::time_point expectedAt;
        std::atomic_bool queued{false};

        // BGSTerrainManager's 2D quick cull fans out from the camera at the horizontal FOV. That suits a level camera,
        // but pitched down it dropped the LOD chunks under the screen's bottom corners. While live it keeps every chunk
        // and lets their 3D multibound test cull.
        std::atomic_bool passQuickCull{false};
        void (*recomputeQuickCull)(RE::BGSTerrainManager*, const RE::NiCamera*) = nullptr;

        // First-person body mods uncull the player's models every frame, even paused, and Main::DrawWorld_PreRender
        // draws the arms over the map whenever the first-person model is unculled. This runs between the two.
        std::array<std::atomic<RE::NiAVObject*>, 2> heldPlayer{};

        void RecomputeQuickCull(RE::BGSTerrainManager* manager, const RE::NiCamera* camera) {
            recomputeQuickCull(manager, camera);
            if (!passQuickCull) return;
            for (auto& held : heldPlayer)
                if (auto* object = held.load()) object->SetAppCulled(true);
            constexpr double kReach = 1e7;   // past any worldspace edge
            const auto& eye = camera->world.translate;
            const auto cull = view::QuickCullPassingAll(eye.x, eye.y, kReach);
            const auto point = [](const view::Point2& p) { return RE::NiPoint2{static_cast<float>(p.x), static_cast<float>(p.y)}; };
            auto& data = manager->cullData;
            data.frustNearLeft = point(cull.nearLeft);
            data.frustFarLeft = point(cull.farLeft);
            data.frustNearRight = point(cull.nearRight);
            data.frustFarRight = point(cull.farRight);
        }

        // Game thread.
        RE::TESWorldSpace* liveWorld = nullptr;
        std::string refused, failed;   // packs that stay on the drawn map until the map closes
        bool posed = false;
        std::chrono::steady_clock::time_point enteredAt;
        std::optional<std::pair<double, double>> streamedFrom;   // focus of the last full LOD update
        struct Saved {
            RE::NiTransform cameraRoot;
            float nearPlane = 0, farPlane = 0;
            std::vector<std::pair<RE::NiPointer<RE::NiAVObject>, bool>> culled;
            bool hudVisible = false;
            std::vector<std::pair<RE::TESWeather*, std::array<float, 18>>> weatherFog;
            std::vector<std::pair<RE::TESImageSpace*, float>> weatherBlur;
            bool godRaysOff = false;
            std::optional<std::array<std::uint32_t, 2>> lockedLOD;
            bool simpleWater = false;
            bool lockedUpdates = false;
            bool previsOff = false;
            bool imageSpaceModifiers = true;
            float customNear = 0, customFar = 0;
            bool customNearActive = false, customFarActive = false;
        } saved;

        void Publish(std::shared_ptr<const Lens> lens) {
            std::scoped_lock lock(mutex);
            current = std::move(lens);
            if (!current || current->ready) expected.clear();
        }

        RE::NiNode* CameraRoot() {
            auto* camera = RE::PlayerCamera::GetSingleton();
            return camera ? camera->cameraRoot.get() : nullptr;
        }

        Scaleform::GFx::Movie* HudMovie() {
            const auto hud = fusionui::fo4::menurefs::Get<RE::HUDMenu>();
            return hud ? hud->uiMovie.get() : nullptr;
        }

        void Cull(RE::NiAVObject* object) {
            if (!object) return;
            saved.culled.emplace_back(RE::NiPointer<RE::NiAVObject>(object), object->GetAppCulled());
            object->SetAppCulled(true);
        }

        template <class T>
        T At(const void* base, std::size_t offset) {
            T value;
            std::memcpy(&value, static_cast<const std::byte*>(base) + offset, sizeof(T));
            return value;
        }

        // Terrain LOD chunks that loaded and attached. Offsets of BGSTerrainNode (ChunkHandle 0x08, MapChunkHandle 0x20,
        // pChildren 0x30 of four 0x50-byte nodes, uiNodeState 0x40), BSResource::Entry (Ctrl 0xC, Data 0x20) and
        // BGSTerrainChunk (bAttached 0x21) match on OG and AE 1.11.240 (BGSTerrainNode::SetMapMode
        // disassembly).
        int AttachedChunks(const void* node, std::uint32_t minLevel) {
            int attached = 0;
            if (const auto* entry = At<const void*>(node, 0x08)) {
                const auto state = At<std::uint32_t>(entry, 0xC) & 0x70000000;
                const auto* chunk = At<const void*>(entry, 0x20);
                if ((state == 0x30000000 || state == 0x40000000) && chunk && At<bool>(chunk, 0x21)) ++attached;
            }
            const auto level = (At<std::uint32_t>(node, 0x40) >> 21) & 0x3FC;
            if (const auto* children = At<const std::byte*>(node, 0x30); children && level > minLevel)
                for (int i = 0; i < 4; ++i) attached += AttachedChunks(children + i * 0x50, minLevel);
            return attached;
        }

        // BGSTerrainManager: pRootNode 0x10, iMinLevel 0x20 (same sources).
        int AttachedChunks(const RE::TESWorldSpace& world) {
            const void* manager = world.terrainManager;
            const auto* root = manager ? At<const void*>(manager, 0x10) : nullptr;
            return root ? AttachedChunks(root, At<std::uint32_t>(manager, 0x20)) : 0;
        }

        // Skyrim's map forces a World Map Weather with far fog. Fallout4.esm has none, so from map height the current
        // weather's fog hides the whole world. Raising the fog max isn't enough: past 75% of the fog range the engine
        // ramps fog to opaque anyway (so the horizon meets the sky), and from map height every pixel is past that. So
        // Sky::UpdateFog's inputs, the current and last weather's fogData (near/far [0..3] day and night, max [6]/[7]),
        // go past any map camera's far plane, and come back on leaving, before the undo transition's Sky::Update.
        //
        // Two more things fog up the map. Fog, rain and storm weathers blur by distance through their image spaces' depth
        // of field, which from map height covers the whole screen; its strength is read by the same Sky::Update(0). God
        // rays (volumetric light) veil everything below the camera.
        constexpr float kFogNear = 1.0e7F;
        constexpr float kFogFar = 2.0e7F;

        void ClearWeatherHaze() {
            saved.godRaysOff = std::exchange(RE::NVGodrays::GetRuntimeDisabled(), true);
            auto* sky = RE::Sky::GetSingleton();
            if (!sky) return;
            for (auto* weather : {sky->currentWeather, sky->lastWeather}) {
                if (!weather || std::ranges::contains(saved.weatherFog, weather, &decltype(saved.weatherFog)::value_type::first)) continue;
                saved.weatherFog.emplace_back(weather, std::to_array(weather->fogData));
                auto& fog = weather->fogData;
                spdlog::info("live map: weather {:08X} fog (day {}-{}, night {}-{}, max {} / {}) moved out", weather->GetFormID(),
                             fog[0], fog[1], fog[2], fog[3], fog[6], fog[7]);
                fog[0] = fog[2] = kFogNear;
                fog[1] = fog[3] = kFogFar;
                fog[6] = fog[7] = 0.0F;
                for (auto* imageSpace : weather->imageSpace) {
                    if (!imageSpace || std::ranges::contains(saved.weatherBlur, imageSpace, &decltype(saved.weatherBlur)::value_type::first)) continue;
                    saved.weatherBlur.emplace_back(imageSpace, std::exchange(imageSpace->data.dofData.strength, 0.0F));
                }
            }
        }

        void RestoreWeatherHaze() {
            for (const auto& [weather, fog] : saved.weatherFog) std::ranges::copy(fog, weather->fogData);
            for (const auto& [imageSpace, strength] : saved.weatherBlur) imageSpace->data.dofData.strength = strength;
            RE::NVGodrays::GetRuntimeDisabled() = saved.godRaysOff;
        }

        // Map mode loads one locked LOD level for the whole world ([MapMenu] uLockedTerrainLOD 32 /
        // uLockedObjectMapLOD 16): coarse land, and Fallout4.esm has level-16 objects for only 20 areas of the
        // Commonwealth. The live map streams the game's normal LOD around the point it looks at instead. Locked to a
        // level no node has (levels are multiples of 4), the transition hides the normal LOD and loads nothing; the
        // settings come back after the undo, whose LeaveMapMode reads them.
        constexpr std::uint32_t kNoLevel = 0;

        std::array<RE::Setting*, 2> LockedLODSettings() {
            return {RE::GetINISetting("uLockedTerrainLOD:MapMenu"), RE::GetINISetting("uLockedObjectMapLOD:MapMenu")};
        }

        void LockMapLOD(const std::array<std::uint32_t, 2>& levels) {
            static REL::Relocation<void (*)()> refreshSettings{ids::TerrainNodeRefreshSettings};
            const auto settings = LockedLODSettings();
            for (std::size_t i = 0; i < settings.size(); ++i) settings[i]->SetUInt(levels[i]);
            refreshSettings();
        }

        // BGSTerrainManager::UPDATE_TYPE: 2 re-runs the whole node tree, PARTIAL one node per call.
        constexpr std::uint32_t kFullUpdate = 2;
        constexpr std::uint32_t kPartialUpdate = 1;
        constexpr double kFullUpdateDistance = 4096.0;   // one cell

        void UpdateLOD(void* manager, const RE::NiPoint3& view, std::uint32_t type) {
            static REL::Relocation<void (*)(void*, const RE::NiPoint3*, const std::uint32_t*, bool)> update{ids::TerrainManagerUpdate};
            update(manager, &view, &type, false);
        }

        bool& LockedUpdates() {
            static REL::Relocation<bool*> flag{ids::TerrainLockedUpdates};
            return *flag;
        }

        // BSShaderManager::State::timerValues (private in CommonLib; State + 0x28, read there by BGSTerrainNode::UpdateFade
        // on OG 1.10.163 and AE 1.11.240): [1] is the frame delta, which ShaderTimer zeroes in menu mode, [3] the real one.
        float* ShaderTimers() {
            return reinterpret_cast<float*>(reinterpret_cast<std::byte*>(RE::BSShaderManager::State::GetSingleton()) + 0x28);
        }

        // The live map runs the LOD update from the ground point it looks at (LOD ranges are 2D): finest LOD there,
        // coarser toward the edges, loaded in the background. The game's own update job (UpdatePartialBGSTerrainManager)
        // keeps running behind the map from the player's eyes, and the two flipped the chunks between them from coarse to
        // fine (coastlines and water flickered), so the job is locked out and only this update runs. Each update clips
        // LOD around the player's loaded cells again, which map mode culls, so the clip is cleared after it.
        void StreamLOD(const view::LivePose& pose) {
            static REL::Relocation<void (*)(const RECT*)> setLoadedRange{ids::SetLoadedRange};
            auto* manager = liveWorld ? liveWorld->terrainManager : nullptr;
            if (!manager) return;
            const bool moved = !streamedFrom || std::hypot(pose.focusX - streamedFrom->first, pose.focusY - streamedFrom->second) >= kFullUpdateDistance;
            if (moved) streamedFrom.emplace(pose.focusX, pose.focusY);
            LockedUpdates() = false;
            // Object LOD blocks fade in (and the ones they replace fade out) by the shader frame delta, which is 0 while the
            // map pauses the game: blocks loaded here stayed invisible, so only the LOD loaded before the map opened showed.
            auto* timers = ShaderTimers();
            const float frameDelta = timers[1];
            timers[1] = timers[3];
            UpdateLOD(manager, {static_cast<float>(pose.focusX), static_cast<float>(pose.focusY), static_cast<float>(pose.z)},
                      moved ? kFullUpdate : kPartialUpdate);
            timers[1] = frameDelta;
            LockedUpdates() = true;
            constexpr RECT kEmpty{};
            setLoadedRange(&kEmpty);
        }

        bool& SimpleWater() {
            static REL::Relocation<bool*> flag{ids::SimpleWaterMode};
            return *flag;
        }

        // While previs is on, BGSTerrainManager::UpdateMultiBoundVisibility tests no terrain chunk or object LOD block,
        // so none of them drew and the live map showed only the sky wherever precombines and previs are in use.
        // PlayerCharacter::UpdateCamera turns previs off once the camera leaves the previs data of the cell under it,
        // but over the map camera's unloaded cells it keeps the state from before the map; this is the call it makes.
        void KeepPrevisOff() {
            if (!RE::BSPreCulledObjects::QEnabled()) return;
            RE::BSPreCulledObjects::SetTempDisabled(true, true);
            saved.previsOff = true;
        }

        // Main::OnIdle skips OnIdle_UpdateImageSpace only while the game's MapMenu is open. Under this menu it runs every
        // frame and put the player's active modifiers (hit blur, low health, chems) back over the map's image space,
        // frozen at their strength while the game is paused, so the map blurred whenever one was running.
        bool& ImageSpaceModifiersEnabled() {
            static REL::Relocation<bool*> flag{ids::ImageSpaceModifiersEnabled};
            return *flag;
        }

        void Exit() {
            if (!liveWorld) return;
            passQuickCull = false;
            for (auto& held : heldPlayer) held = nullptr;
            RestoreWeatherHaze();
            static REL::Relocation<void (*)()> undoImmediateTransition{ids::WorldMapUndoImmediateTransition};
            static REL::Relocation<bool*> inMapMode{ids::WorldMapInMapMode};
            static REL::Relocation<void (*)(RE::Precipitation*)> flushPrecipitation{ids::PrecipitationFlushAll};
            // The undo restores the weather by creating its rain anew over the pointers to the rain already falling, which
            // stayed in the scene with nothing left to move or remove it: frozen streaks in front of the camera.
            if (auto* sky = RE::Sky::GetSingleton(); sky && sky->precip && *inMapMode) flushPrecipitation(sky->precip);
            // Undoes the camera-move transition too: LOD, culled cells, sky and weather, image space, water.
            // It does nothing unless bInMapMode is set.
            undoImmediateTransition();
            LockedUpdates() = saved.lockedUpdates;
            SimpleWater() = saved.simpleWater;
            ImageSpaceModifiersEnabled() = saved.imageSpaceModifiers;
            // PlayerCharacter::UpdateCamera re-checks previs from the player's camera on the next frame.
            if (saved.previsOff) RE::BSPreCulledObjects::SetTempDisabled(false, true);
            if (saved.lockedLOD) LockMapLOD(*saved.lockedLOD);
            streamedFrom.reset();
            if (auto* scene = RE::Main::GetWorldRootNode()) {
                scene->customNearDistance = saved.customNear;
                scene->customFarDistance = saved.customFar;
                scene->customNearDistanceActive = saved.customNearActive;
                scene->customFarDistanceActive = saved.customFarActive;
            }
            if (auto* camera = RE::Main::WorldRootCamera()) {
                camera->viewFrustum.near = saved.nearPlane;
                camera->viewFrustum.far = saved.farPlane;
            }
            if (auto* root = CameraRoot()) {
                root->local = saved.cameraRoot;
                RE::NiUpdateData update{};
                root->Update(update);
                // Leaving map mode showed every loaded LOD chunk again, parents and children; a full update from the
                // player's camera settles them now rather than one node a frame once the game runs.
                if (auto* manager = liveWorld->terrainManager) UpdateLOD(manager, root->world.translate, kFullUpdate);
            }
            for (const auto& [object, culled] : saved.culled) object->SetAppCulled(culled);
            if (auto* hud = HudMovie(); hud && saved.hudVisible) hud->SetVisible(true);
            saved = {};
            liveWorld = nullptr;
            posed = false;
            Publish(nullptr);
            spdlog::info("live map: left map mode");
        }

        void Fail(const std::string& pack, std::string_view reason) {
            spdlog::warn("live map: {} falls back to the drawn map: {}", pack, reason);
            Exit();
            failed = pack;
        }

        bool Enter(RE::TESWorldSpace& world, const std::string& pack) {
            static REL::Relocation<RE::TESWorldSpace* (*)()> determineMapWorld{ids::WorldMapDetermineMapWorld};
            static REL::Relocation<bool*> inMapMode{ids::WorldMapInMapMode};
            static REL::Relocation<void (*)()> doImmediateTransition{ids::WorldMapDoImmediateTransition};
            static REL::Relocation<void (*)()> doCameraMoveTransition{ids::WorldMapDoCameraMoveTransition};
            auto* root = CameraRoot();
            auto* camera = RE::Main::WorldRootCamera();
            if (!root || !camera || *inMapMode) return false;
            const auto& frustum = camera->viewFrustum;
            std::string reason;
            if (frustum.ortho || !(frustum.right > 0) || !(frustum.top > 0))
                reason = "the world camera has no perspective frustum";
            else if (const auto* mapped = determineMapWorld(); mapped != &world)
                reason = std::format("the engine maps {} instead (the player's world, or the default world when this one has no LOD)",
                                     mapped && !mapped->editorID.empty() ? mapped->editorID.c_str() : "<none>");
            if (!reason.empty()) {
                if (refused != pack) spdlog::info("live map: {} keeps the drawn map: {}", pack, reason);
                refused = pack;
                return false;
            }
            saved = {root->local, frustum.near, frustum.far};
            if (const auto* scene = RE::Main::GetWorldRootNode()) {
                saved.customNear = scene->customNearDistance;
                saved.customFar = scene->customFarDistance;
                saved.customNearActive = scene->customNearDistanceActive;
                saved.customFarActive = scene->customFarDistanceActive;
            }
            liveWorld = &world;
            enteredAt = std::chrono::steady_clock::now();
            // Before the transitions: their Sky::Update(0) is the only one while the map pauses the game
            // (Main::OnIdle_UpdateSky skips menu mode), so it must see the haze already gone.
            ClearWeatherHaze();
            if (const auto [terrain, objects] = LockedLODSettings(); terrain && objects) {
                saved.lockedLOD = std::array{terrain->GetUInt(), objects->GetUInt()};
                LockMapLOD({kNoLevel, kNoLevel});
            }
            saved.simpleWater = SimpleWater();
            saved.lockedUpdates = LockedUpdates();
            saved.imageSpaceModifiers = std::exchange(ImageSpaceModifiersEnabled(), false);
            // The engine keeps every Full LOD reference (large landmarks, always loaded) in the world's sky cell, which
            // the transition culls with the loaded cells; the map shows them again. Leaving map mode unculls them anyway.
            std::vector<RE::NiAVObject*> fullLOD;
            if (auto* sky = world.skyCell; sky && sky->loadedData && sky->loadedData->cell3D)
                for (auto& child : sky->loadedData->cell3D->children)
                    if (child && !child->GetAppCulled()) fullLOD.push_back(child.get());
            // Loaded cells culled, previs off, LOD no longer clipped around them, sky in full mode with the current
            // weather (Fallout4.esm leaves World Map Weather empty), sun culled.
            doImmediateTransition();
            doCameraMoveTransition();
            for (auto* node : fullLOD) node->SetAppCulled(false);
            // The transition switches water to the simple pass, which Fallout 4 runs only inside the local map's own
            // render; on the live map the terrain LOD's water did not show with it. Water draws the normal way instead.
            SimpleWater() = false;
            if (!*inMapMode) {
                Fail(pack, "the world-map transition did not start");
                return false;
            }
            // The terrain manager leaves map mode (its normal LOD shows again and StreamLOD drives it); the LOD keeps
            // its per-cell pieces in the culled loaded cells, as map mode has it.
            static REL::Relocation<void (*)(void*, bool)> setTerrainMapMode{ids::TerrainManagerSetMapMode};
            static REL::Relocation<bool*> disableSegments{ids::DisableSegmentedTriShapes};
            setTerrainMapMode(world.terrainManager, false);
            *disableSegments = true;
            LockedUpdates() = true;
            passQuickCull = true;
            // Get3D() is the first-person model in first person: culling it beside firstPerson3D saved it twice, and the
            // restore left first person (arms and weapon) hidden.
            if (auto* player = RE::PlayerCharacter::GetSingleton()) {
                Cull(player->Get3D(false));
                Cull(player->firstPerson3D.get());
                heldPlayer[0] = player->Get3D(false);
                heldPlayer[1] = player->firstPerson3D.get();
            }
            // The map is see-through now, so the game's HUD would show under it.
            if (auto* hud = HudMovie()) {
                saved.hudVisible = hud->GetVisible();
                hud->SetVisible(false);
            }
            refused.clear();
            const auto& config = Config();
            const view::LiveLens lens{config.livePitch * std::numbers::pi / 180.0, frustum.right, frustum.top, config.liveMinHeight};
            Publish(std::make_shared<const Lens>(Lens{pack, lens, false}));
            spdlog::info("live map: {} in map mode (frustum l{} r{} t{} b{} near {} far {})", pack, frustum.left, frustum.right,
                         frustum.top, frustum.bottom, frustum.near, frustum.far);
            return true;
        }

        // FreeCameraState::Update's body: the camera root from yaw (0 = north) and pitch (positive looks down).
        void Apply(const view::LivePose& pose, const Lens& lens) {
            auto* root = CameraRoot();
            auto* camera = RE::Main::WorldRootCamera();
            if (!root || !camera) return;
            root->local.rotate.FromEulerAnglesZXY(0.0F, static_cast<float>(lens.lens.pitch), 0.0F);
            root->local.translate = {static_cast<float>(pose.x), static_cast<float>(pose.y), static_cast<float>(pose.z)};
            camera->viewFrustum.near = static_cast<float>(pose.nearPlane);
            camera->viewFrustum.far = static_cast<float>(pose.farPlane);
            // DrawWorld::Begin rebuilds this frustum every frame from the world scene graph's near and far (only a
            // free camera escapes it): left alone it cut the world off at 353840 and z-fought from a near plane of 15.
            if (auto* scene = RE::Main::GetWorldRootNode()) {
                scene->customNearDistance = static_cast<float>(pose.nearPlane);
                scene->customFarDistance = static_cast<float>(pose.farPlane);
                scene->customNearDistanceActive = true;
                scene->customFarDistanceActive = true;
            }
            RE::NiUpdateData update{};
            root->Update(update);
            StreamLOD(pose);
            if (posed) return;
            posed = true;
            // worldToCam's last row is the view direction; north and down is what the map frames.
            const auto& m = camera->worldToCam;
            const float length = std::hypot(m[3][0], m[3][1], m[3][2]);
            spdlog::info("live map: camera at ({:.0f}, {:.0f}, {:.0f}) looking ({:.2f}, {:.2f}, {:.2f})", pose.x, pose.y, pose.z,
                         m[3][0] / length, m[3][1] / length, m[3][2] / length);
            if (!(m[3][1] > 0 && m[3][2] < 0)) spdlog::warn("live map: the world camera does not look north and down");
        }

        void CheckReady(const Lens& lens) {
            const int chunks = AttachedChunks(*liveWorld);
            if (posed && chunks > 0) {
                spdlog::info("live map: {} terrain LOD chunks attached", chunks);
                Publish(std::make_shared<const Lens>(Lens{lens.pack, lens.lens, true}));
            } else if (std::chrono::steady_clock::now() - enteredAt > kLodTimeout) {
                Fail(lens.pack, chunks > 0 ? "the camera was not posed within 3 seconds"
                                           : "no terrain LOD attached within 3 seconds");
            }
        }

        void Tick(const Pending& request) {
            // Turning Pause game on takes effect through the UI message queue, a frame or more later: the world must
            // not run a frame in map mode, so map mode waits for the engine's own pause.
            const auto* ui = RE::UI::GetSingleton();
            auto* world = Config().liveMap && !request.pack.empty() && request.pack != failed && ui && ui->GameIsPaused()
                ? MapBridge::Get().LiveWorld(request.pack) : nullptr;
            // Several packs can draw one worldspace; the lens belongs to one of them.
            if (const auto entered = Current(); liveWorld && (world != liveWorld || !entered || entered->pack != request.pack)) Exit();
            if (!world || (!liveWorld && !Enter(*world, request.pack))) {
                Publish(nullptr);
                return;
            }
            const auto lens = Current();
            if (!lens) return;
            KeepPrevisOff();
            if (request.pose) Apply(*request.pose, *lens);
            if (!lens->ready) CheckReady(*lens);
        }
    }

    std::shared_ptr<const Lens> Current() {
        std::scoped_lock lock(mutex);
        return current;
    }

    bool ReadProjection(view::LiveProjection& projection) {
        const auto* camera = RE::Main::WorldRootCamera();
        if (!camera) return false;
        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 4; ++column) projection.m[row * 4 + column] = camera->worldToCam[row][column];
        projection.portLeft = camera->port.left;
        projection.portRight = camera->port.right;
        projection.portTop = camera->port.top;
        projection.portBottom = camera->port.bottom;
        return projection.portRight != projection.portLeft && projection.portTop != projection.portBottom;
    }

    void Request(const std::string& pack, const std::optional<view::LivePose>& pose) {
        {
            std::scoped_lock lock(mutex);
            pending = Pending{pack, pose};
        }
        if (queued.exchange(true)) return;
        fusionui::QueueGameTask([] {
            queued = false;
            std::optional<Pending> request;
            {
                std::scoped_lock lock(mutex);
                request.swap(pending);
            }
            if (request) Tick(*request);
        });
    }

    void Expect(const std::string& pack) {
        if (!Config().liveMap || !MapBridge::Get().LiveWorld(pack)) return;
        std::scoped_lock lock(mutex);
        expected = pack;
        expectedAt = std::chrono::steady_clock::now();
    }

    bool Expected(const std::string& pack) {
        std::scoped_lock lock(mutex);
        return expected == pack && std::chrono::steady_clock::now() - expectedAt < kExpectTimeout;
    }

    void Leave() {
        {
            // A frame drawn just before the close must not take the world back into map mode.
            std::scoped_lock lock(mutex);
            pending.reset();
            expected.clear();
        }
        Exit();
        refused.clear();
        failed.clear();
    }

    void Install() {
        const auto site = RE::ID::TES::UpdateMultiBoundVisibility.address() +
                          (REX::FModule::IsRuntimeOG() ? ids::QuickCullCallOG : ids::QuickCullCallAE);
        const auto* code = reinterpret_cast<const std::uint8_t*>(site);
        std::int32_t displacement = 0;
        std::memcpy(&displacement, code + 1, sizeof(displacement));
        if (code[0] != 0xE8 || site + 5 + displacement != RE::ID::BGSTerrainManager::RecomputeQuickCullData.address()) {
            spdlog::warn("live map: TES::UpdateMultiBoundVisibility does not call RecomputeQuickCullData where expected; "
                         "LOD under the live map's bottom corners may be missing");
            return;
        }
        auto& trampoline = REL::GetTrampoline();
        // Room for both of the plugin's call patches, here and in InstantTravel, whichever installs first.
        if (trampoline.empty()) trampoline.create(28);
        recomputeQuickCull = reinterpret_cast<decltype(recomputeQuickCull)>(trampoline.write_call<5>(site, RecomputeQuickCull));
    }
}
