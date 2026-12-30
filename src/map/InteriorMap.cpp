#include "pch.h"
#include "map/InteriorMap.h"
#include "map/InteriorFloors.h"
#include "map/LocalMapColor.h"
#include "GameIDs.h"
#include "fusionui/fo4/MenuRefs.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <chrono>
#include <mutex>
#include <limits>
#include <RE/L/LOADED_CELL_DATA.h>
#include <RE/B/BSPortalGraph.h>
#include <RE/B/BSMultiBoundRoom.h>
#include <RE/B/BSGraphics.h>
#include <RE/B/BSShaderUtil.h>
#include <RE/N/NavMesh.h>
#include <fusionframework/Hooks.h>

#undef far  // windows.h

namespace fo76mm::interior {
    namespace {
        using Clock = std::chrono::steady_clock;
        std::mutex mutex;
        std::uint32_t requested = 0;
        double requestedRange = 0;
        bool requestedRealistic = false, requestedFog = false;
        std::uint64_t requestedGeneration = 0, renderedGeneration = 0;
        Surface surface;
        fusionui::Texture texture;
        void* renderer = nullptr;
        std::uint32_t renderedCell = 0;
        Clock::time_point nextRender;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> sceneCopy;
        constexpr int kAllFloors = -1, kFollowPlayer = -2;
        int chosenFloor = kFollowPlayer, playerFloor = 0;  // under the mutex
        // Game thread.
        std::vector<float> floorCuts;
        std::uint32_t floorCutsCell = 0;
        int drawnFloor = kAllFloors;
        float wholeTop = 0, wholeBottom = 0;

        // The save picture is a copy of render target 1 taken as a menu opens (BGSSaveLoadManager::BufferSceneScreenShot,
        // OG and AE), and LocalMapRenderer draws through that target, so a save made after a capture showed the local map.
        class KeepSceneTarget {
        public:
            KeepSceneTarget() {
                auto* targets = RE::BSGraphics::RenderTargetManager::GetSingleton();
                auto* data = RE::BSGraphics::GetRendererData();
                if (!targets || !data) return;
                scene_ = reinterpret_cast<ID3D11Texture2D*>(targets->GetRenderTarget(1).texture);
                context_ = reinterpret_cast<ID3D11DeviceContext*>(data->context);
                if (!scene_ || !context_) return;
                D3D11_TEXTURE2D_DESC want{}, have{};
                scene_->GetDesc(&want);
                if (sceneCopy) sceneCopy->GetDesc(&have);
                if (!sceneCopy || have.Width != want.Width || have.Height != want.Height || have.Format != want.Format ||
                    have.MipLevels != want.MipLevels || have.ArraySize != want.ArraySize || have.SampleDesc.Count != want.SampleDesc.Count) {
                    want.Usage = D3D11_USAGE_DEFAULT;
                    want.BindFlags = want.CPUAccessFlags = want.MiscFlags = 0;
                    sceneCopy.Reset();
                    Microsoft::WRL::ComPtr<ID3D11Device> device;
                    scene_->GetDevice(&device);
                    if (FAILED(device->CreateTexture2D(&want, nullptr, &sceneCopy))) { scene_ = nullptr; return; }
                }
                context_->CopyResource(sceneCopy.Get(), scene_);
            }
            ~KeepSceneTarget() {
                if (scene_) context_->CopyResource(scene_, sceneCopy.Get());
            }
            KeepSceneTarget(const KeepSceneTarget&) = delete;
            KeepSceneTarget& operator=(const KeepSceneTarget&) = delete;

        private:
            ID3D11Texture2D* scene_{};
            ID3D11DeviceContext* context_{};
        };
        std::uint64_t (*originalDraw)(RE::Main*, bool) = nullptr;
        void (*originalWaitForThreads)() = nullptr;
        bool worldDrawn = false;  // main thread

        // Between frames nobody holds the device context, and overlays drawn at Present may have left it in their own state.
        // Outside a frame Renderer::SetPerFrameConstants uploads nothing, so the map drew through the UI's last 3D camera
        // (Interface3D) and wrote no pixel: the map showed the player's view left in the G-buffer.
        class UseRenderer {
        public:
            UseRenderer() {
                RE::BSGraphics::Renderer::GetSingleton()->Lock();
                static REL::Relocation<void (*)(RE::BSGraphics::Renderer*)> reset{RE::ID::BSGraphics::Renderer::ResetState};
                reset(RE::BSGraphics::Renderer::GetSingleton());
                insideFrame_ = std::exchange(RE::BSGraphics::State::GetSingleton()->insideFrame, true);
            }
            ~UseRenderer() {
                RE::BSGraphics::State::GetSingleton()->insideFrame = insideFrame_;
                RE::BSGraphics::Renderer::GetSingleton()->Unlock();
            }
            UseRenderer(const UseRenderer&) = delete;
            UseRenderer& operator=(const UseRenderer&) = delete;

        private:
            bool insideFrame_{};
        };

        struct LocalCamera : RE::TESCamera {
            RE::NiPoint3 maxExtent, minExtent;
            RE::BSTSmartPointer<RE::TESCameraState> defaultState;
            RE::NiPointer<RE::NiCamera> renderCamera;
            float zRotation;
        };
        static_assert(sizeof(LocalCamera) == 0x68);
        static_assert(sizeof(RE::BSCullingProcess) == 0x1A0);

        struct AccumulateCell {
            void* renderer;
            bool land;
        };
        std::uint32_t (*originalAccumulateCell)(AccumulateCell*, RE::TESObjectCELL*) = nullptr;

        // The engine's local map draws a cell's land, statics, portals and multibounds; ours adds its small statics
        // (the Pip-Boy's map is unchanged). Never the dynamic node: with it drawn, arriving at Red Rocket (1.11.240)
        // hung BSShaderAccumulator::RenderBatches in a cyclic render-pass list.
        std::uint32_t AccumulateMapCell(AccumulateCell* functor, RE::TESObjectCELL* cell) {
            const auto result = originalAccumulateCell(functor, cell);
            if (!renderer || functor->renderer != renderer || !cell || !cell->loadedData || !cell->loadedData->cell3D) return result;
            auto* camera = reinterpret_cast<LocalCamera*>(static_cast<std::byte*>(renderer) + sizeof(RE::BSCullingProcess))->renderCamera.get();
            const auto& children = cell->loadedData->cell3D->children;
            const auto index = static_cast<std::uint16_t>(RE::TESObjectCELL::CELLNODE::kSmallObjects);
            auto* node = index < children.size() ? children[index].get() : nullptr;
            if (!camera || !node) return result;
            const bool culled = node->GetAppCulled();
            node->SetAppCulled(false);
            RE::BSShaderUtil::AccumulateScene(camera, node, *static_cast<RE::BSCullingProcess*>(renderer), false);
            node->SetAppCulled(culled);
            return result;
        }

        void DestroyRenderer() {
            if (!renderer) return;
            static REL::Relocation<void (*)(void*)> destroy{ids::LocalMapDestroy};
            destroy(renderer);
            RE::free(renderer);
            renderer = nullptr;
        }

        bool UpdateCamera(LocalCamera* camera) {
            const auto* cell = RE::PlayerCharacter::GetSingleton()->GetParentCell();
            const auto* loaded = cell->loadedData;
            const auto limit = std::numeric_limits<float>::max();
            RE::NiPoint3 min{limit, limit, limit}, max{-limit, -limit, -limit};
            const auto accumulate = [&](auto&& self, RE::NiAVObject* object) -> void {
                if (!object) return;
                if (auto* node = object->IsNode()) {
                    for (const auto& child : node->children) self(self, child.get());
                } else if (object->IsGeometry()) {
                    const auto& b = object->worldBound;
                    const auto r = b.fRadius;
                    if (!std::isfinite(r) || r <= 0 || !std::isfinite(b.center.x) ||
                        !std::isfinite(b.center.y) || !std::isfinite(b.center.z)) return;
                    min.x = std::min(min.x, b.center.x - r); max.x = std::max(max.x, b.center.x + r);
                    min.y = std::min(min.y, b.center.y - r); max.y = std::max(max.y, b.center.y + r);
                    min.z = std::min(min.z, b.center.z - r); max.z = std::max(max.z, b.center.z + r);
                }
            };
            const auto& children = loaded->cell3D->children;
            // Actor and editor-marker groups must not move or inflate the dungeon's frame.
            for (const auto group : {RE::TESObjectCELL::CELLNODE::kStatic, RE::TESObjectCELL::CELLNODE::kDynamic,
                RE::TESObjectCELL::CELLNODE::kMultibound, RE::TESObjectCELL::CELLNODE::kSmallObjects}) {
                const auto index = static_cast<std::uint16_t>(group);
                if (index < children.size()) accumulate(accumulate, children[index].get());
            }
            for (const auto& combined : loaded->preCombined) accumulate(accumulate, combined.get());
            accumulate(accumulate, loaded->combinedObjects.get());
            accumulate(accumulate, loaded->multiBoundNode.get());
            if (loaded->portalGraph) {
                accumulate(accumulate, loaded->portalGraph->portalNodeRoot.get());
                for (const auto& room : loaded->portalGraph->multiBoundRoomList) accumulate(accumulate, room.get());
                for (const auto& object : loaded->portalGraph->alwayRenderChildren) accumulate(accumulate, object.get());
            }
            if (min.x > max.x || !std::isfinite(max.x - min.x) || !std::isfinite(max.y - min.y) || !std::isfinite(max.z - min.z)) return false;
            const RE::NiPoint3 center{(min.x + max.x) * 0.5F, (min.y + max.y) * 0.5F, (min.z + max.z) * 0.5F};
            static REL::Relocation<void (*)(LocalCamera*, const RE::NiPoint3&, const RE::NiPoint3&)> extents{ids::LocalMapSetExtents};
            static REL::Relocation<void (*)(LocalCamera*, const RE::NiPoint3&)> position{ids::LocalMapSetInitialPosition};
            extents(camera, max, min);
            position(camera, center);
            return true;
        }

        // Navmesh obstacles may rewrite these arrays on another thread: a failed read is no floors, never a crash.
        template <class T>
        bool ReadMemory(const void* from, T* to, std::size_t count) {
            SIZE_T read = 0;
            return ReadProcessMemory(GetCurrentProcess(), from, to, count * sizeof(T), &read) && read == count * sizeof(T);
        }

        template <class T>
        std::vector<T> ReadArray(const void* array, std::uint32_t limit) {
            struct {
                const void* data;
                std::uint32_t capacity, unused, size, unused2;
            } header{};
            static_assert(sizeof(header) == sizeof(RE::BSTArray<T>));
            std::vector<T> values;
            if (!ReadMemory(array, &header, 1) || !header.size || header.size > limit || header.size > header.capacity) return values;
            values.resize(header.size);
            if (!ReadMemory(header.data, values.data(), values.size())) values.clear();
            return values;
        }

        std::vector<floors::Triangle> WalkableTriangles(const RE::TESObjectCELL* cell) {
            std::vector<floors::Triangle> result;
            if (!cell->navMeshes) return result;
            constexpr std::uint32_t kMaxItems = 0xFFFF;
            for (const auto* form : ReadArray<const RE::NavMesh*>(cell->navMeshes, 1024)) {
                if (!form) continue;
                const RE::BSNavmesh* mesh = form;
                struct Vertex { float x, y, z; };
                struct Triangle { std::uint16_t vertices[3]; std::uint16_t unused[9]; };
                static_assert(sizeof(Vertex) == sizeof(RE::BSNavmeshVertex) && sizeof(Triangle) == sizeof(RE::BSNavmeshTriangle));
                const auto vertices = ReadArray<Vertex>(&mesh->vertices, kMaxItems);
                for (const auto& triangle : ReadArray<Triangle>(&mesh->triangles, kMaxItems)) {
                    floors::Triangle points;
                    bool valid = true;
                    for (std::size_t i = 0; i < 3; ++i) {
                        valid = valid && triangle.vertices[i] < vertices.size();
                        if (valid) points[i] = {vertices[triangle.vertices[i]].x, vertices[triangle.vertices[i]].y, vertices[triangle.vertices[i]].z};
                    }
                    if (valid) result.push_back(points);
                }
            }
            return result;
        }

        int FloorToDraw(const RE::PlayerCharacter* player) {
            if (floorCuts.empty()) return kAllFloors;
            const auto position = player->GetPosition();
            std::scoped_lock lock(mutex);
            playerFloor = floors::Follow(floorCuts, position.z, std::min(playerFloor, static_cast<int>(floorCuts.size())));
            return chosenFloor == kFollowPlayer || chosenFloor > static_cast<int>(floorCuts.size()) ? playerFloor : chosenFloor;
        }

        // LocalMapCamera::DefaultState::Update (OG 1350591, AE 2194688) puts the near plane at maxExtent.z and the far
        // plane a constant below minExtent.z. Render calls it only after handing the engine the camera.
        void FrameFloor(void* localMap, LocalCamera* camera, int floor, bool fog) {
            if (floorCuts.empty() || !camera->renderCamera) return;
            camera->maxExtent.z = wholeTop;
            camera->minExtent.z = wholeBottom;
            camera->Update();
            if (floor < 0) return;
            const auto& view = *camera->renderCamera;
            const float constant = wholeBottom - (view.world.translate.z - view.viewFrustum.far);
            const auto index = static_cast<std::size_t>(floor);
            if (index < floorCuts.size()) camera->maxExtent.z = floorCuts[index];
            if (index > 0) {
                camera->minExtent.z = floorCuts[index - 1];
                // The engine hangs a new fog overlay halfway between the extents and Render keeps it, so make it while
                // they are the floor's own: later minExtent.z can be above the near plane, which would clip it.
                static REL::Relocation<void (*)(void*)> setupFog{ids::LocalMapSetupFogOfWar};
                if (fog) setupFog(localMap);
                camera->minExtent.z += constant;
            }
            camera->Update();
        }

        void UpdateExteriorCamera(LocalCamera* camera, double range) {
            RE::NiPoint3 min, max;
            static REL::Relocation<void (*)(RE::NiPoint3&, RE::NiPoint3&, bool)> loadedArea{ids::LocalMapLoadedAreaExtents};
            loadedArea(min, max, false);
            const RE::NiPoint3 center{(min.x + max.x) * 0.5F, (min.y + max.y) * 0.5F, (min.z + max.z) * 0.5F};
            // Cover a rotated square plus walking between captures; only attached terrain is rendered.
            const auto width = static_cast<float>(range * 2 * std::sqrt(2.0) + 1024);
            min.x = center.x - width / 2; min.y = center.y - width / 2;
            max.x = center.x + width / 2; max.y = center.y + width / 2;
            static REL::Relocation<void (*)(LocalCamera*, const RE::NiPoint3&, const RE::NiPoint3&)> extents{ids::LocalMapSetExtents};
            static REL::Relocation<void (*)(LocalCamera*, const RE::NiPoint3&)> position{ids::LocalMapSetInitialPosition};
            static REL::Relocation<void (*)(LocalCamera*, float, float)> frustum{ids::LocalMapSetMinFrustum};
            extents(camera, max, min);
            position(camera, center);
            frustum(camera, width, width);
        }

        void Capture() {
            std::uint32_t cell;
            std::uint64_t generation;
            double range;
            bool realistic, fogOfWar;
            {
                std::scoped_lock lock(mutex);
                cell = requested;
                generation = requestedGeneration;
                range = requestedRange;
                realistic = requestedRealistic;
                fogOfWar = requestedFog;
            }
            if (cell != renderedCell || generation != renderedGeneration) {
                DestroyRenderer();
                drawnFloor = kAllFloors;
                renderedCell = cell;
                renderedGeneration = generation;
                nextRender = {};
                std::scoped_lock lock(mutex);
                texture.Release();
                surface = {};
            }
            if (!cell) return;
            if (const auto* player = RE::PlayerCharacter::GetSingleton(); renderer && player && range <= 0 && FloorToDraw(player) != drawnFloor) nextRender = {};
            if (Clock::now() < nextRender) return;
            // In workshop mode a BSRenderPass command record was freed between LocalMapRenderer::Render's cull and
            // its replay (ProcessCommandBuffer memcpy CTD). Vanilla never renders the local map there, so keep the
            // last capture until the menu closes.
            if (fusionui::fo4::menurefs::IsOpen<RE::WorkshopMenu>()) return;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* parent = player ? player->GetParentCell() : nullptr;
            const bool exterior = range > 0;
            if (!parent || !parent->IsAttached() || parent->IsInterior() == exterior) return;
            if ((exterior ? (parent->worldSpace ? parent->worldSpace->GetFormID() : 0) : parent->GetFormID()) != cell) return;
            nextRender = Clock::now() + std::chrono::milliseconds(500);
            if (!renderer) {
                if (!parent->loadedData || !parent->loadedData->refsFullyLoaded || !parent->loadedData->cell3D) return;
                static REL::Relocation<void* (*)(bool)> init{ids::LocalMapInit};
                renderer = init(false);
                if (!renderer) return;
                auto* camera = reinterpret_cast<LocalCamera*>(static_cast<std::byte*>(renderer) + sizeof(RE::BSCullingProcess));
                if (!exterior && !UpdateCamera(camera)) { DestroyRenderer(); return; }
                static REL::Relocation<void (*)(LocalCamera*, float)> rotate{ids::LocalMapSetRotation};
                static REL::Relocation<void (*)(LocalCamera*, float, float)> frustum{ids::LocalMapSetMinFrustum};
                rotate(camera, 0);
                if (!exterior) {
                    const auto width = std::max({1024.0F, camera->maxExtent.x - camera->minExtent.x,
                        (camera->maxExtent.y - camera->minExtent.y) * 16.0F / 9.0F}) * 1.05F;
                    frustum(camera, width, width * 9.0F / 16.0F);
                    wholeTop = camera->maxExtent.z;
                    wholeBottom = camera->minExtent.z;
                    if (floorCutsCell != cell) {
                        const auto triangles = WalkableTriangles(parent);
                        floorCuts = floors::Cuts(triangles);
                        floorCutsCell = triangles.empty() ? 0 : cell;
                    }
                    {
                        std::scoped_lock lock(mutex);
                        playerFloor = floors::FloorAt(floorCuts, player->GetPosition().z);
                    }
                    spdlog::info("interior map: rendering full cell {:08X}, geometry bounds ({:.0f},{:.0f})..({:.0f},{:.0f}), width {:.0f}, {} floors",
                        cell, camera->minExtent.x, camera->minExtent.y, camera->maxExtent.x, camera->maxExtent.y, width, floorCuts.size() + 1);
                }
            }
            // The native fog mesh caches GetSeenValue in vertex alpha; resample exploration for every capture.
            reinterpret_cast<RE::NiPointer<RE::NiNode>*>(static_cast<std::byte*>(renderer) + 0x2A8)->reset();
            if (exterior) UpdateExteriorCamera(reinterpret_cast<LocalCamera*>(static_cast<std::byte*>(renderer) + sizeof(RE::BSCullingProcess)), range);
            else {
                drawnFloor = FloorToDraw(player);
                FrameFloor(renderer, reinterpret_cast<LocalCamera*>(static_cast<std::byte*>(renderer) + sizeof(RE::BSCullingProcess)), drawnFloor, fogOfWar && !realistic);
            }
            const auto captureStart = Clock::now();
            static REL::Relocation<RE::NiTexture* (*)(void*, bool)> render{RE::ID::LocalMapRenderer::Render};
            static REL::Relocation<bool*> fogEnabled{ids::LocalMapFogEnabled};
            auto* targets = RE::BSGraphics::RenderTargetManager::GetSingleton();
            const UseRenderer useRenderer;
            const KeepSceneTarget keepScene;
            // Keep the albedo target leased for the GPU composition after Render releases its own lease.
            if (realistic) targets->AcquireRenderTarget(22);
            const bool previousFog = *fogEnabled;
            *fogEnabled = fogOfWar && !realistic;
            RE::NiPointer<RE::NiTexture> image{render(renderer, !realistic)};
            *fogEnabled = previousFog;
            fusionui::Texture color;
            if (realistic) {
                color = RenderLocalMapColor(reinterpret_cast<ID3D11ShaderResourceView*>(targets->GetRenderTarget(22).srView),
                    reinterpret_cast<ID3D11ShaderResourceView*>(targets->GetRenderTarget(27).srView));
                targets->ReleaseRenderTarget(22);
                static bool warned = false;
                if (!color && !warned) spdlog::warn("local map: color capture unavailable; check native albedo/normal buffers and D3D11 support");
                warned = !color;
            }
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> colorView;
            colorView.Attach(color.srv);
            auto* srv = colorView ? colorView.Get() : image && image->rendererTexture ? *reinterpret_cast<ID3D11ShaderResourceView**>(image->rendererTexture) : nullptr;
            if (!srv) return;
            Microsoft::WRL::ComPtr<ID3D11Resource> resource;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> native;
            srv->GetResource(&resource);
            if (FAILED(resource.As(&native))) return;
            D3D11_TEXTURE2D_DESC description{};
            native->GetDesc(&description);
            const auto* camera = reinterpret_cast<LocalCamera*>(static_cast<std::byte*>(renderer) + sizeof(RE::BSCullingProcess))->renderCamera.get();
            if (!camera) return;
            const auto& f = camera->viewFrustum;
            const auto& p = camera->world.translate;
            const auto& right = camera->world.rotate.entry[2];
            const auto& up = camera->world.rotate.entry[1];
            Surface captured{cell, p.x + right.x * f.left + up.x * f.top,
                p.y + right.y * f.left + up.y * f.top,
                (f.right - f.left) * right.x, (f.top - f.bottom) * up.y,
                static_cast<int>(description.Width), static_cast<int>(description.Height), exterior, static_cast<bool>(colorView)};
            if (!std::isfinite(captured.width) || !std::isfinite(captured.height) || captured.width <= 0 || captured.height <= 0) return;
            if (!exterior) {
                captured.floorCuts = floorCuts;
                captured.floor = drawnFloor;
            }
            if (exterior) {
                // The grid is centred on the player's cell.
                constexpr double kCell = 4096.0;
                const auto* grids = RE::GetINISetting("uGridsToLoad:General");
                const double half = grids ? static_cast<double>(grids->GetUInt() / 2) : 2.0;
                const double x = parent->GetDataX(), y = parent->GetDataY();
                captured.loadedLeft = (x - half) * kCell;
                captured.loadedRight = (x + half + 1) * kCell;
                captured.loadedBottom = (y - half) * kCell;
                captured.loadedTop = (y + half + 1) * kCell;
            }
            std::scoped_lock lock(mutex);
            if (requested != cell || requestedGeneration != generation) return;
            srv->AddRef();
            texture.Release();
            texture = {srv, captured.pixelsX, captured.pixelsY};
            surface = captured;
            static std::uint64_t captures = 0;
            static Clock::time_point nextCaptureLog;
            ++captures;
            if (Clock::now() >= nextCaptureLog) {
                nextCaptureLog = Clock::now() + std::chrono::seconds(10);
                const auto position = player->GetPosition();
                const auto milliseconds = std::chrono::duration<double, std::milli>(Clock::now() - captureStart).count();
                spdlog::info("local map: {} {} capture {} source {:08X}, fog {}, CPU {:.1f} ms, player ({:.0f},{:.0f},{:.0f}), frame ({:.0f},{:.0f}) {:.0f}x{:.0f}",
                    exterior ? "exterior" : "interior", captured.realistic ? "color" : "native", captures, cell, fogOfWar && !realistic,
                    milliseconds, position.x, position.y, position.z,
                    captured.left, captured.top, captured.width, captured.height);
            }
        }

        // `background` is the loading screen, drawn from another thread.
        std::uint64_t DrawWorldAndUI(RE::Main* main, bool background) {
            if (!background) worldDrawn = true;
            return originalDraw(main, background);
        }

        // Until this wait returns, the engine's job thread runs beside the main thread, the drawing of the world included.
        // Its cleanup jobs free render passes, and one freed and reused mid-capture crashes or hangs the map's draw list.
        // From here to the next frame's jobs only the main thread touches the meshes.
        void WaitForThreads() {
            originalWaitForThreads();
            if (std::exchange(worldDrawn, false)) Capture();
        }
    }

    void Install() {
        fusionframework::hooks::Install({RE::ID::Main::DrawWorld_And_UI, reinterpret_cast<void*>(&DrawWorldAndUI),
            reinterpret_cast<void**>(&originalDraw)}, "local map captures");
        fusionframework::hooks::Install({ids::JobListWaitForThreads, reinterpret_cast<void*>(&WaitForThreads),
            reinterpret_cast<void**>(&originalWaitForThreads)}, "local map captures");
        fusionframework::hooks::Install({ids::LocalMapAccumulateCell, reinterpret_cast<void*>(&AccumulateMapCell),
            reinterpret_cast<void**>(&originalAccumulateCell)}, "local map objects");
    }

    bool Available() {
        const auto* player = RE::PlayerCharacter::GetSingleton();
        const auto* cell = player ? player->GetParentCell() : nullptr;
        return cell && cell->IsInterior() && cell->IsAttached();
    }

    void Request(std::uint32_t cell, double exteriorRange, bool realistic, bool fogOfWar) {
        exteriorRange = std::isfinite(exteriorRange) && exteriorRange > 0 ? std::clamp(exteriorRange, 1024.0, 16384.0) : 0;
        std::scoped_lock lock(mutex);
        if (requested != cell || (requestedRange > 0) != (exteriorRange > 0) || requestedRealistic != realistic || requestedFog != fogOfWar) {
            ++requestedGeneration;
            surface = {};
        }
        requested = cell;
        requestedRange = exteriorRange;
        requestedRealistic = realistic;
        requestedFog = fogOfWar;
    }

    void StepFloor(int direction) {
        std::scoped_lock lock(mutex);
        const int top = static_cast<int>(surface.floorCuts.size());
        if (!top) return;
        const int floor = chosenFloor == kFollowPlayer ? playerFloor : chosenFloor;
        if (direction == 0) chosenFloor = floor == kAllFloors ? kFollowPlayer : kAllFloors;
        else {
            const int next = floor == kAllFloors ? playerFloor : std::clamp(floor + direction, 0, top);
            chosenFloor = next == playerFloor ? kFollowPlayer : next;
        }
    }

    void FollowFloor() { std::scoped_lock lock(mutex); chosenFloor = kFollowPlayer; }

    Surface Snapshot() { std::scoped_lock lock(mutex); return surface; }

    void Invalidate() {
        std::scoped_lock lock(mutex);
        ++requestedGeneration;
        surface = {};
        texture.Release();
    }

    fusionui::Texture AcquireTexture(std::uint32_t cell) {
        std::scoped_lock lock(mutex);
        if (surface.cell != cell || !texture) return {};
        texture.srv->AddRef();
        return texture;
    }

    fusionui::Texture AcquireExterior(Surface& captured) {
        std::scoped_lock lock(mutex);
        if (!requestedRange || !surface.exterior || surface.cell != requested || !texture) return {};
        captured = surface;
        texture.srv->AddRef();
        return texture;
    }
}
