#include "pch.h"
#include "map/RealtimePipboy.h"

#include "GameIDs.h"
#include "map/GlanceArmClips.h"
#include "map/GlanceHologramClips.h"
#include "map/MapBridge.h"
#include "map/MapHotkey.h"
#include "map/MapMenuPolicy.h"
#include "map/RealtimePipboyPolicy.h"
#include "ui/MapClient.h"
#include "client/ClientRuntime.h"
#include "fusionui/fo4/MenuRefs.h"

#include <fusionframework/Hooks.h>

#include <RE/B/BSModelDB.h>
#include <RE/N/NiCloningProcess.h>
#include <RE/N/NiUpdateData.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <atomic>
#include <chrono>
#include <mutex>
#include <unordered_map>

namespace fo76mm::realtime_pipboy {
    namespace {
        using Microsoft::WRL::ComPtr;
        namespace arm = glance_arm;

        constexpr auto kMenuName = "B21_PipboyGlanceMenu";
        constexpr auto kRendererName = "B21_PipboyGlance";
        // The geometry PipboyManager::RefreshPipboyRenderSurface shows the Pip-Boy menus on.
        constexpr auto kScreenGeometry = "Screen:0";
        // A HUD mode no crosshair lists; the HUD has none that hides the crosshair alone (compass modes are a subset).
        constexpr auto kHudMode = "DialogueCameraMode";
        // Interface3D::Renderer::InitialOffscreenTarget of a Pip-Boy-sized renderer with the Pip-Boy post effect (OG
        // and AE): its menus draw here before the screen effect copies the result to the target the screen samples.
        constexpr std::size_t kMenuTarget = 61;
        constexpr auto kPipboyModel = "Pipboy\\CharacterAssets\\Pipboy.nif";
        // The renderer takes any geometry whose name starts with kScreenGeometry, so the clone shows the map without
        // retargeting it; the exact name stays free, so the arm-has-a-screen check never mistakes the clone for a Pip-Boy.
        constexpr auto kHologramGeometry = "Screen:0 FusionMap hologram";
        // The Pip-Boy's effect-shader copy of its screen (same size and UVs as Screen:0). Effect shaders blend, like
        // Fusion HUD's Quick-Boy screen; a lighting-shader Screen:0 clone drew nothing once it had a blend.
        constexpr auto kHologramSource = "ScreenStealthBoy:0";
        constexpr float kHologramGlow = 1.6F;

        enum class Phase { Lowered, Raising, Up, Lowering };
        std::atomic<Phase> phase{Phase::Lowered};
        std::atomic<double> phaseStart{};
        double pipboyClosedAt = -1e9;
        bool switchedFromThird = false;
        bool hudPushed = false;
        RE::BSTSmartPointer<RE::BSInputEnableLayer> inputLayer;
        std::atomic<Glance> glance{Glance::Pipboy};
        // The map's quad over the power-armor gauntlet: made on the first hologram, attached while one is up. Leaked like
        // Surface, since a static NiPointer would release into the engine after it has shut down.
        auto& hologram = *new RE::NiPointer<RE::NiAVObject>;

        struct Clips {
            std::span<const arm::Key> raise, hold, lower;
            const float (*shoulder)[3];
            const float (*forearm)[3];
        };

        const Clips& ClipsFor(Glance g) {
            static const Clips pipboy{arm::kRaise, arm::kHoldLoop, arm::kLower, &arm::kShoulder, &arm::kForearm};
            static const Clips holo{arm::hologram::kRaise, arm::hologram::kHoldLoop, arm::hologram::kLower, &arm::hologram::kShoulder,
                                    &arm::hologram::kForearm};
            return g == Glance::Hologram ? holo : pipboy;
        }

        double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

        void SetPhase(Phase next) {
            phaseStart = Now();
            phase = next;
        }

        class Surface final : public fusionui::Client {
        public:
            static Surface& Get() {
                // The engine owns references into this client until process shutdown.
                static auto* instance = new Surface;
                return *instance;
            }

            void Draw(const fusionui::FrameContext& frame) override {
                std::scoped_lock lock(mutex_);
                if (!wanted_.Width) return;
                if (!target_ || made_.Width != wanted_.Width || made_.Height != wanted_.Height || made_.Format != wanted_.Format) {
                    made_ = wanted_;
                    view_.Reset();
                    target_.Reset();
                    auto desc = wanted_;
                    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                    desc.Usage = D3D11_USAGE_DEFAULT;
                    desc.CPUAccessFlags = desc.MiscFlags = 0;
                    if (FAILED(frame.d3d->CreateTexture2D(&desc, nullptr, &target_)) ||
                        FAILED(frame.d3d->CreateRenderTargetView(target_.Get(), nullptr, &view_))) {
                        spdlog::error("Pip-Boy glance: cannot draw into a {}x{} format {} target", desc.Width, desc.Height,
                                      static_cast<int>(desc.Format));
                        target_.Reset();
                        view_.Reset();
                        return;
                    }
                    spdlog::info("Pip-Boy glance: drawing the map at {}x{}", desc.Width, desc.Height);
                }
                ID3D11RenderTargetView* previous[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
                ComPtr<ID3D11DepthStencilView> depth;
                frame.context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, previous, &depth);
                auto* view = view_.Get();
                frame.context->OMSetRenderTargets(1, &view, nullptr);
                constexpr float clear[]{0, 0, 0, 1};
                frame.context->ClearRenderTargetView(view, clear);
                FUSIONUI_Frame output{};
                output.size = sizeof(output);
                output.displayWidth = static_cast<float>(made_.Width);
                output.displayHeight = static_cast<float>(made_.Height);
                output.deltaSeconds = frame.deltaSeconds;
                output.device = frame.d3d;
                output.context = frame.context;
                output.cursorX = output.cursorY = -1.0F;
                runtime_.Render(output);
                frame.context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, previous, depth.Get());
                for (auto* previousView : previous) if (previousView) previousView->Release();
            }

            void OnDeviceLost() override {
                std::scoped_lock lock(mutex_);
                runtime_.DeviceLost();
                view_.Reset();
                target_.Reset();
            }

            // Render thread, in the renderer's menu pass with `destination` bound; the first call sizes the map.
            void CopyTo(ID3D11DeviceContext* context, ID3D11Texture2D* destination) {
                std::scoped_lock lock(mutex_);
                D3D11_TEXTURE2D_DESC desc{};
                destination->GetDesc(&desc);
                if (desc.Width != wanted_.Width || desc.Height != wanted_.Height || desc.Format != wanted_.Format) {
                    wanted_ = desc;
                    return;
                }
                if (target_) context->CopyResource(destination, target_.Get());
            }

        private:
            ui::MapClient map_{ui::MapClient::View::Glance};
            fusionui::client::ClientRuntime runtime_{map_, "B21_PipboyGlanceSurface", false, false};
            std::mutex mutex_;
            D3D11_TEXTURE2D_DESC wanted_{}, made_{};
            ComPtr<ID3D11Texture2D> target_;
            ComPtr<ID3D11RenderTargetView> view_;
        };

        // Shows the menu target on the 1st-person Pip-Boy screen the way PipboyManager::EnablePipboyShader does for
        // the Pip-Boy (off power armor), under our own name so the PipboyMenu's renderer is never touched.
        RE::Interface3D::Renderer* ScreenRenderer() {
            static auto* renderer = [] {
                auto* created = RE::Interface3D::Renderer::Create(RE::BSFixedString(kRendererName), RE::UI_DEPTH_PRIORITY::kStandard, 0.0F, false);
                if (!created) return created;
                created->MainScreen_SetBackgroundMode(RE::Interface3D::BackgroundMode::kLive);
                created->Offscreen_SetDisplayMode(RE::Interface3D::ScreenMode::kWorldAttached, kScreenGeometry, "");
                created->Offscreen_SetRenderTargetSize(RE::Interface3D::OffscreenMenuSize::kPipboy);
                created->Offscreen_SetPostEffect(RE::Interface3D::PostEffect::kPipboy);
                created->MainScreen_SetHideScreenWhenDisabled(false);
                created->pipfx.doScanlines = true;
                return created;
            }();
            return renderer;
        }

        float IniFloat(const char* name, float fallback) {
            auto* setting = RE::GetINISetting(name);
            return setting ? setting->GetFloat() : fallback;
        }

        float HologramEmit() { return IniFloat("fPipboyScreenEmitIntensity:Display", 1.0F) * kHologramGlow; }

        // Exists only while the arm is up: it gives the renderer a menu to draw, and ticks the glance every UI frame.
        class GlanceMenu final : public RE::IMenu {
        public:
            GlanceMenu() {
                menuFlags.set(RE::UI_MENU_FLAGS::kCustomRendering, RE::UI_MENU_FLAGS::kAllowSaving);
                menuName = kMenuName;
                customRendererName = kRendererName;
                inputEventHandlingEnabled = false;
                // Nothing to advance; the renderer skips menus that never did.
                hasDoneFirstAdvanceMovie = true;
            }

            static RE::IMenu* Create(const RE::UIMessage&) { return new GlanceMenu(); }

            bool PassesRenderConditionText(RE::MENU_RENDER_CONTEXT reason, const RE::BSFixedString& renderer) const override {
                if (reason == RE::MENU_RENDER_CONTEXT::kRenderImagespace && renderer == customRendererName) CopyMap();
                return RE::IMenu::PassesRenderConditionText(reason, renderer);
            }

            void AdvanceMovie(float delta, std::uint64_t time) override;

        private:
            // The menu pass asks with the menu target bound; the same question earlier in the frame finds another target.
            static void CopyMap() {
                auto* targets = RE::BSGraphics::RenderTargetManager::GetSingleton();
                auto* data = RE::BSGraphics::GetRendererData();
                if (!targets || !data) return;
                const auto& target = targets->GetRenderTarget(kMenuTarget);
                auto* context = reinterpret_cast<ID3D11DeviceContext*>(data->context);
                ComPtr<ID3D11RenderTargetView> bound;
                context->OMGetRenderTargets(1, &bound, nullptr);
                if (!target.texture || bound.Get() != reinterpret_cast<ID3D11RenderTargetView*>(target.rtView)) return;
                Surface::Get().CopyTo(context, reinterpret_cast<ID3D11Texture2D*>(target.texture));
            }
        };

        RE::NiAVObject* FirstPerson3D() {
            auto* player = RE::PlayerCharacter::GetSingleton();
            return player ? player->Get3D(true) : nullptr;
        }

        PlayerState ReadPlayer() {
            PlayerState s;
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* ui = RE::UI::GetSingleton();
            if (!player || !ui) {
                s.dead = true;
                return s;
            }
            s.dead = player->IsDead(false);
            s.ragdoll = player->knockState != 0;
            if (auto* camera = RE::PlayerCamera::GetSingleton()) {
                const auto* current = camera->currentState.get();
                const auto is = [&](RE::CameraState state) { return current == camera->cameraStates[state].get(); };
                s.cameraBusy = !(is(RE::CameraState::kFirstPerson) || is(RE::CameraState::k3rdPerson) ||
                                 is(RE::CameraState::kPCTransition) || is(RE::CameraState::kTween));
            }
            s.dialogue = fusionui::fo4::menurefs::IsOpen("DialogueMenu");
            s.furniture = player->DoGetSitSleepState() != RE::SIT_SLEEP_STATE::kNormal;
            s.scripted = player->interactingState != RE::INTERACTING_STATE::kNotInteracting || player->inSyncAnim;
            const auto gun = player->gunState;
            s.aiming = gun == RE::GUN_STATE::kSighted || gun == RE::GUN_STATE::kFireSighted || gun == RE::GUN_STATE::kBlocked ||
                       player->wantBlocking;
            s.reloading = gun == RE::GUN_STATE::kReloading;
            // Button events don't reach MapHotkey while the glance's menu is open, so the shot itself lowers the arm.
            s.attacking = gun == RE::GUN_STATE::kFire || gun == RE::GUN_STATE::kThrowing;
            if (auto* input = RE::BSInputEnableManager::GetSingleton()) {
                constexpr auto kMoveLook = std::to_underlying(RE::UserEvents::USER_EVENT_FLAG::kMovement) |
                                           std::to_underlying(RE::UserEvents::USER_EVENT_FLAG::kLooking);
                const auto forced = std::to_underlying(input->forceEnableInputUserEventsFlags.get());
                const auto enabled = std::to_underlying(input->cachedInputUserEventsFlags.get());
                s.controlsLocked = (forced & kMoveLook) == 0 && (enabled & kMoveLook) != kMoveLook;
            }
            auto* root = FirstPerson3D();
            s.noScreen = !root || !root->GetObjectByName(RE::BSFixedString(kScreenGeometry));
            s.powerArmor = RE::PowerArmor::PlayerInPowerArmor();
            s.pipboyOpen = fusionui::fo4::menurefs::IsOpen<RE::PipboyMenu>();
            s.secondsSincePipboyClosed = static_cast<float>(Now() - pipboyClosedAt);
            return s;
        }

        bool AttachHologram();

        // False when the glance can't come up (the full-screen map opens instead).
        bool Raise(Glance kind) {
            auto* player = RE::PlayerCharacter::GetSingleton();
            auto* renderer = ScreenRenderer();
            if (!player || !renderer) return false;
            glance = kind;
            if (kind == Glance::Hologram && !AttachHologram()) return false;
            if (auto* camera = RE::PlayerCamera::GetSingleton()) {
                switchedFromThird = camera->currentState.get() == camera->cameraStates[RE::CameraState::k3rdPerson].get();
                if (switchedFromThird) {
                    static REL::Relocation<void (*)(RE::PlayerCamera*)> force1st{ids::PlayerCameraForce1stPerson};
                    force1st(camera);
                }
            }
            if (auto* input = RE::BSInputEnableManager::GetSingleton(); input && !inputLayer) {
                input->AllocateNewLayer(inputLayer, "Fusion Map Pip-Boy glance");
                if (inputLayer) {
                    using User = RE::UserEvents::USER_EVENT_FLAG;
                    using Other = RE::OtherInputEvents::OTHER_EVENT_FLAG;
                    // Fighting stays enabled: disabled events lose their user-event name, so a click could neither
                    // lower the arm nor fire.
                    const auto user = std::to_underlying(User::kActivate) |
                                      std::to_underlying(User::kJumping) | std::to_underlying(User::kVATS) |
                                      std::to_underlying(User::kMainFour) | std::to_underlying(User::kPOVSwitch);
                    const auto other = std::to_underlying(Other::kActivation) | std::to_underlying(Other::kVATS) |
                                       std::to_underlying(Other::kFavorites);
                    input->EnableUserEvent(inputLayer->layerID, static_cast<User>(user), false, RE::UserEvents::SENDER_ID::kMenu);
                    input->EnableOtherEvent(inputLayer->layerID, static_cast<Other>(other), false, RE::UserEvents::SENDER_ID::kMenu);
                }
            }
            if (!hudPushed) {
                RE::SendHUDMessage::PushHUDMode(RE::HUDModeType(kHudMode));
                hudPushed = true;
            }
            renderer->MainScreen_SetWorldAttached3D(FirstPerson3D());
            // A hologram gives off light and takes none.
            if (kind == Glance::Hologram) {
                renderer->MainScreen_SetWorldAttachedMenuIntensity(0.0F, HologramEmit());
                // The effect shader's alpha scales with it (Quick-Boy sets it from fHUDOpacity).
                renderer->MainScreen_SetOpacityAlpha(1.0F);
            }
            else
                renderer->MainScreen_SetWorldAttachedMenuIntensity(IniFloat("fPipboyScreenDiffuseIntensity:Display", 0.15F),
                                                                   IniFloat("fPipboyScreenEmitIntensity:Display", 1.0F));
            renderer->Enable(false);
            fusionui::Open(Surface::Get());
            RE::UIMessageQueue::GetSingleton()->AddMessage(kMenuName, RE::UI_MESSAGE_TYPE::kShow);
            RE::UIUtils::PlayMenuSound("UIPipBoyAccessUp");
            SetPhase(Phase::Raising);
            spdlog::info("Pip-Boy glance: raised{}{}", kind == Glance::Hologram ? " (power-armor hologram)" : "",
                         switchedFromThird ? " (from third person)" : "");
            return true;
        }

        void Lower() {
            RE::UIUtils::PlayMenuSound("UIPipBoyAccessDown");
            SetPhase(Phase::Lowering);
        }

        void Update() {
            const auto current = phase.load();
            if (current == Phase::Lowered) return;
            if (Blocked(ReadPlayer(), glance)) {
                Reset();
                return;
            }
            if (current != Phase::Lowering && MapHotkey::HoldLost()) {
                Lower();
                return;
            }
            const auto& clips = ClipsFor(glance);
            const auto elapsed = static_cast<float>(Now() - phaseStart);
            if (current == Phase::Raising && elapsed >= arm::Duration(clips.raise)) SetPhase(Phase::Up);
            else if (current == Phase::Lowering && elapsed >= arm::Duration(clips.lower)) Reset();
            else if (glance == Glance::Hologram)
                if (auto* renderer = ScreenRenderer()) renderer->MainScreen_SetWorldAttachedMenuIntensity(0.0F, HologramEmit() * arm::HologramFlicker(Now()));
        }

        void GlanceMenu::AdvanceMovie(float delta, std::uint64_t time) {
            RE::IMenu::AdvanceMovie(delta, time);
            Update();
        }

        struct Rig {
            RE::BSFlattenedBoneTree* tree = nullptr;
            int camera = -1, chainParent = -1;
            std::array<int, arm::kBoneCount> bones{};
        };

        RE::BSFlattenedBoneTree* FindTree(RE::NiAVObject* object) {
            if (!object) return nullptr;
            if (auto* tree = netimmerse_cast<RE::BSFlattenedBoneTree*>(object)) return tree;
            if (auto* node = object->IsNode())
                for (auto& child : node->children)
                    if (auto* found = FindTree(child.get())) return found;
            return nullptr;
        }

        RE::NiTransform& Local(RE::BSFlattenedBoneTree& tree, int bone) {
            auto& entry = tree.bone[bone];
            return entry.node ? entry.node->local : entry.local;
        }

        // The engine's NiMatrix3 entries hold R^T (row vectors); the clips are column-vector rotations.
        arm::Quat ToQuat(const RE::NiMatrix3& m) {
            const float rows[3][3]{{m.entry[0].x, m.entry[1].x, m.entry[2].x}, {m.entry[0].y, m.entry[1].y, m.entry[2].y},
                                   {m.entry[0].z, m.entry[1].z, m.entry[2].z}};
            return arm::FromMatrix(rows);
        }

        void SetRotation(RE::NiMatrix3& m, arm::Quat q) {
            float rows[3][3];
            arm::ToMatrix(q, rows);
            for (int r = 0; r < 3; ++r) {
                m.entry[r].x = rows[0][r];
                m.entry[r].y = rows[1][r];
                m.entry[r].z = rows[2][r];
            }
        }

        RE::NiPoint3 Rotate(arm::Quat q, const RE::NiPoint3& v) {
            float m[3][3];
            arm::ToMatrix(q, m);
            return {m[0][0] * v.x + m[0][1] * v.y + m[0][2] * v.z, m[1][0] * v.x + m[1][1] * v.y + m[1][2] * v.z,
                    m[2][0] * v.x + m[2][1] * v.y + m[2][2] * v.z};
        }

        struct Model {
            arm::Quat rotation;
            RE::NiPoint3 translate;
            float scale = 1;
        };

        Model ModelTransform(RE::BSFlattenedBoneTree& tree, int bone) {
            Model model;
            for (; bone >= 0; bone = tree.bone[bone].parent) {
                const auto& local = Local(tree, bone);
                const auto rotation = ToQuat(local.rotate);
                model = {arm::Multiply(rotation, model.rotation), local.translate + Rotate(rotation, model.translate) * local.scale,
                         local.scale * model.scale};
            }
            return model;
        }

        std::optional<Rig> Bind(RE::BSFlattenedBoneTree* tree) {
            const auto find = [&](const char* name) {
                const auto it = tree->boneMap.find(RE::BSFixedString(name));
                return it != tree->boneMap.end() ? it->second : -1;
            };
            Rig rig{tree, find("Camera")};
            for (std::size_t i = 0; i < arm::kBoneCount; ++i) rig.bones[i] = find(arm::kBones[i]);
            if (rig.camera < 0 || std::ranges::find(rig.bones, -1) != rig.bones.end()) return std::nullopt;
            rig.chainParent = tree->bone[rig.bones[0]].parent;
            return rig;
        }

        // The Pip-Boy's own screen shape with the screen glow's additive blend: the geometry, material and UVs the
        // glance renderer already shows the map on, so there is no second renderer and no new asset.
        RE::NiPointer<RE::NiAVObject> CloneHologramQuad() {
            RE::BSModelDB::DBTraits::ArgsType args{};
            args.prepareAfterLoad = true;
            args.performProcess = true;
            args.loadTextures = true;
            RE::NiPointer<RE::NiNode> pipboy;
            if (RE::BSModelDB::Demand(kPipboyModel, &pipboy, args) != RE::BSResource::ErrorCode::kNone || !pipboy) return nullptr;
            auto* screen = pipboy->GetObjectByName(RE::BSFixedString(kHologramSource));
            if (!screen || !screen->IsGeometry()) return nullptr;
            RE::NiCloningProcess cloning{};
            cloning.copyType = RE::NiCloningProcess::CopyType::kCopyExact;
            cloning.scale = {1.0F, 1.0F, 1.0F};
            RE::NiPointer<RE::NiObject> copy{screen->CreateClone(cloning)};
            // NiObject::Clone calls ProcessClone on the source after its virtual CreateClone.
            screen->ProcessClone(cloning);
            auto* quad = copy ? copy->IsGeometry() : nullptr;
            if (!quad) return nullptr;
            quad->name = RE::BSFixedString(kHologramGeometry);
            // Additive (src alpha, one), so the map's black background vanishes and only the map glows.
            auto* additive = new RE::NiAlphaProperty();
            additive->flags.flags = 0x100D;  // blending on, src alpha, dest one, no sorter (as the shape's own 0x10ED)
            quad->properties[0] = RE::NiPointer<RE::NiProperty>(additive);
            return RE::NiPointer<RE::NiAVObject>(quad);
        }

        // Under LArm_Hand when the bone has a node, so the quad rides the arm like a held weapon; else under the
        // skeleton, where PlaceHologram composes the hand's transform each frame.
        bool AttachHologram() {
            auto* root = FirstPerson3D();
            auto* tree = FindTree(root);
            if (!tree) return false;
            if (!hologram) hologram = CloneHologramQuad();
            if (!hologram) {
                spdlog::warn("Pip-Boy glance: no hologram, {} lacks {}", kPipboyModel, kHologramSource);
                return false;
            }
            auto* hand = root->GetObjectByName(RE::BSFixedString(arm::kBones[arm::kCameraSpaceBones - 1]));
            RE::NiNode* parent = hand && hand->IsNode() ? hand->IsNode() : tree;
            hologram->local.scale = 0.01F;
            parent->AttachChild(hologram.get(), true);
            RE::NiUpdateData update;
            hologram->Update(update);
            spdlog::info("Pip-Boy glance: hologram attached to {}", parent == tree ? "the skeleton (LArm_Hand has no node)" : "LArm_Hand");
            return true;
        }

        void DetachHologram() {
            if (hologram && hologram->parent) hologram->parent->DetachChild(hologram.get());
        }

        void PlaceHologram(RE::BSFlattenedBoneTree& tree, int hand, float weight) {
            if (!hologram || !hologram->parent) return;
            namespace holo = arm::hologram;
            Model model{holo::kQuadRotation, {holo::kQuadTranslate[0], holo::kQuadTranslate[1], holo::kQuadTranslate[2]},
                        holo::kQuadScale * std::max(weight, 0.01F)};
            if (hologram->parent == &tree) {
                const auto at = ModelTransform(tree, hand);
                model = {arm::Multiply(at.rotation, model.rotation), at.translate + Rotate(at.rotation, model.translate) * at.scale,
                         at.scale * model.scale};
            }
            SetRotation(hologram->local.rotate, model.rotation);
            hologram->local.translate = model.translate;
            hologram->local.scale = model.scale;
        }

        // After the 1st-person graph has written this frame's pose and before world transforms are built from it.
        void PoseArm() {
            const auto current = phase.load();
            if (current == Phase::Lowered) return;
            auto* tree = FindTree(FirstPerson3D());
            if (!tree) return;
            static std::optional<Rig> rig;
            if (!rig || rig->tree != tree) {
                rig = Bind(tree);
                if (!rig) {
                    spdlog::warn("Pip-Boy glance: the 1st-person skeleton lacks the arm bones");
                    return;
                }
            }
            const auto kind = glance.load();
            const auto& clips = ClipsFor(kind);
            const auto elapsed = static_cast<float>(Now() - phaseStart);
            const auto sample = current == Phase::Raising ? arm::SampleClip(clips.raise, elapsed, false)
                              : current == Phase::Lowering ? arm::SampleClip(clips.lower, elapsed, false)
                                                           : arm::SampleClip(clips.hold, elapsed, true);
            arm::Pose live;
            for (std::size_t i = 0; i < arm::kBoneCount; ++i) live[i] = ToQuat(Local(*tree, rig->bones[i]).rotate);
            const auto camera = ModelTransform(*tree, rig->camera);
            const auto parent = ModelTransform(*tree, rig->chainParent);
            auto& upper = Local(*tree, rig->bones[0]).translate;
            // The pin holds the framed spot, plus our own slow stride bob and turn; the animated shoulder's sway is
            // left out, since sprint animations shake it rapidly and lift it high.
            static RE::NiPoint3 lastPosition;
            static arm::Stride stride;
            static double swayFrom = -1, lastFrame = 0;
            const auto now = Now();
            const auto position = RE::PlayerCharacter::GetSingleton()->GetPosition();
            arm::Stride::Motion motion;
            if (swayFrom != phaseStart && current == Phase::Raising) {
                swayFrom = phaseStart;
                stride = {};
            } else {
                const auto dt = static_cast<float>(now - lastFrame);
                motion = stride.Advance(std::hypot(position.x - lastPosition.x, position.y - lastPosition.y), dt);
            }
            lastFrame = now;
            lastPosition = position;
            const auto turned = arm::Multiply(camera.rotation, arm::AxisAngle(*clips.forearm, motion.turn));
            const auto posed = arm::Blend(turned, parent.rotation, live, sample, arm::kCameraSpaceBones);
            for (std::size_t i = 0; i < arm::kBoneCount; ++i) SetRotation(Local(*tree, rig->bones[i]).rotate, posed[i]);
            const auto& pin = *clips.shoulder;
            const auto shoulder = RE::NiPoint3{pin[0] + motion.right, pin[1] + motion.up, pin[2]};
            const auto target = camera.translate + Rotate(camera.rotation, shoulder) * camera.scale;
            const auto pinned = Rotate(arm::Conjugate(parent.rotation), target - parent.translate) * (1 / parent.scale);
            upper += (pinned - upper) * sample.weight;
            if (kind == Glance::Hologram) PlaceHologram(*tree, rig->bones[arm::kCameraSpaceBones - 1], sample.weight);
            static double loggedPhaseStart = -1;
            if (current == Phase::Up && loggedPhaseStart != phaseStart) {
                loggedPhaseStart = phaseStart;
                const auto& cam = tree->bone[rig->camera].world;
                const auto& hand = tree->bone[rig->bones[arm::kCameraSpaceBones - 1]].world;
                const auto offset = cam.rotate * (hand.translate - cam.translate);  // R^T: world -> camera bone
                // Measurements for tuning tools/author_glance_arm.py and tools/author_hologram_arm.py, all in Camera-bone space.
                const auto inCamera = [&](const RE::NiPoint3& p) { return cam.rotate * (p - cam.translate); };
                if (kind == Glance::Hologram) {
                    namespace holo = arm::hologram;
                    const auto palm = inCamera(hand.translate + hand.rotate.Transpose() * RE::NiPoint3{holo::kPalm[0], holo::kPalm[1], holo::kPalm[2]} * hand.scale);
                    spdlog::info("Pip-Boy glance: hologram hand at camera-bone ({:.1f}, {:.1f}, {:.1f}), posed for ({:.1f}, {:.1f}, {:.1f}); "
                                 "palm ({:.1f}, {:.1f}, {:.1f}); hand scale {:.3f}",
                                 offset.x, offset.y, offset.z, holo::kHandInCamera[0], holo::kHandInCamera[1], holo::kHandInCamera[2], palm.x,
                                 palm.y, palm.z, hand.scale);
                    if (hologram && hologram->parent) {
                        const auto center = inCamera(hologram->world.translate);
                        const auto axes = cam.rotate * hologram->world.rotate.Transpose();  // columns: the quad's local axes
                        spdlog::info("Pip-Boy glance: hologram quad centre ({:.1f}, {:.1f}, {:.1f}), placed for ({:.1f}, {:.1f}, {:.1f}); "
                                     "scale {:.3f}; x ({:.2f}, {:.2f}, {:.2f}) y ({:.2f}, {:.2f}, {:.2f}) z ({:.2f}, {:.2f}, {:.2f})",
                                     center.x, center.y, center.z, holo::kQuadInCamera[0], holo::kQuadInCamera[1], holo::kQuadInCamera[2],
                                     hologram->world.scale, axes.entry[0].x, axes.entry[1].x, axes.entry[2].x, axes.entry[0].y,
                                     axes.entry[1].y, axes.entry[2].y, axes.entry[0].z, axes.entry[1].z, axes.entry[2].z);
                    }
                } else {
                    spdlog::info("Pip-Boy glance: hand at camera-bone ({:.1f}, {:.1f}, {:.1f}), posed for (-4.2, -6.5, -23.5)", offset.x,
                                 offset.y, offset.z);
                }
                if (auto* screen = FirstPerson3D()->GetObjectByName(RE::BSFixedString(kScreenGeometry))) {
                    const auto center = inCamera(screen->worldBound.center);
                    const auto axes = cam.rotate * screen->world.rotate.Transpose();  // columns: the shape's local axes
                    spdlog::info("Pip-Boy glance: screen centre ({:.1f}, {:.1f}, {:.1f}) radius {:.1f}; local x ({:.2f}, {:.2f}, {:.2f}) "
                                 "y ({:.2f}, {:.2f}, {:.2f}) z ({:.2f}, {:.2f}, {:.2f})",
                                 center.x, center.y, center.z, screen->worldBound.fRadius, axes.entry[0].x, axes.entry[1].x, axes.entry[2].x,
                                 axes.entry[0].y, axes.entry[1].y, axes.entry[2].y, axes.entry[0].z, axes.entry[1].z, axes.entry[2].z);
                }
                if (auto* pc = RE::PlayerCamera::GetSingleton(); pc && pc->cameraRoot) {
                    const auto& root = pc->cameraRoot->world;
                    const auto at = inCamera(root.translate);
                    const auto look = cam.rotate * root.rotate.Transpose();
                    spdlog::info("Pip-Boy glance: render camera at ({:.1f}, {:.1f}, {:.1f}), its x ({:.2f}, {:.2f}, {:.2f}) y ({:.2f}, {:.2f}, "
                                 "{:.2f}); fov world {:.1f} 1st {:.1f}",
                                 at.x, at.y, at.z, look.entry[0].x, look.entry[1].x, look.entry[2].x, look.entry[0].y, look.entry[1].y,
                                 look.entry[2].y, pc->worldFOV, pc->firstPersonFOV);
                }
            }
        }

        bool (*originalUpdateGraphs)(RE::IAnimationGraphManagerHolder*, const void*) = nullptr;

        // Not PlayerCharacter's PostUpdateAnimationGraphManager slot, which ends this function: True First Person turns its
        // body off when that slot is changed, and skips the call while the body shows.
        bool UpdateGraphs(RE::IAnimationGraphManagerHolder* holder, const void* data) {
            const bool updated = originalUpdateGraphs(holder, data);
            if (updated && holder == static_cast<RE::IAnimationGraphManagerHolder*>(RE::PlayerCharacter::GetSingleton())) PoseArm();
            return updated;
        }

        // As the game's own POV key let go: True First Person keeps its first-person view through any other switch to third.
        void ReturnToThirdPerson(RE::PlayerCamera& camera) {
            if (camera.QCameraEquals(RE::CameraState::kFirstPerson)) {
                RE::ButtonEvent tap;
                *reinterpret_cast<std::uintptr_t*>(&tap) = REL::Relocation<std::uintptr_t>{RE::VTABLE::ButtonEvent[0]}.address();
                tap.device = RE::INPUT_DEVICE::kKeyboard;
                tap.eventType = RE::INPUT_EVENT_TYPE::kButton;
                tap.strUserEvent = RE::BSFixedString("TogglePOV");
                tap.heldDownSecs = 1.0F;
                static_cast<RE::BSInputEventUser*>(camera.currentState.get())->OnButtonEvent(&tap);
            }
            // Does nothing once the view is in third person.
            static REL::Relocation<void (*)(RE::PlayerCamera*)> force3rd{ids::PlayerCameraForce3rdPerson};
            force3rd(&camera);
        }

        class MenuSink final : public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
        public:
            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
                if (event.menuName == RE::PipboyMenu::MENU_NAME && !event.opening) pipboyClosedAt = Now();
                if (phase == Phase::Lowered) return RE::BSEventNotifyControl::kContinue;
                if (event.menuName == kMenuName) {
                    if (!event.opening) Reset();
                    return RE::BSEventNotifyControl::kContinue;
                }
                if (!event.opening) return RE::BSEventNotifyControl::kContinue;
                const auto menu = fusionui::fo4::menurefs::Get(event.menuName);
                const map_menu::OpenMenu opened{event.menuName.c_str(), menu && menu->menuFlags.any(
                    RE::UI_MENU_FLAGS::kPausesGame, RE::UI_MENU_FLAGS::kModal, RE::UI_MENU_FLAGS::kUsesMenuContext,
                    RE::UI_MENU_FLAGS::kInventoryItemMenu, RE::UI_MENU_FLAGS::kUsesCursor)};
                if (map_menu::HasBlockingMenu(0, std::span(&opened, 1)) || event.menuName == RE::PipboyMenu::MENU_NAME) Reset();
                return RE::BSEventNotifyControl::kContinue;
            }
        };
    }

    void Install() {
        auto* ui = RE::UI::GetSingleton();
        if (!ui) return;
        ui->RegisterMenu(kMenuName, GlanceMenu::Create);
        static MenuSink sink;
        ui->RegisterSink<RE::MenuOpenCloseEvent>(&sink);
        fusionui::Register(Surface::Get(), {"B21_PipboyGlance", false, false, false, false});
        if (fusionframework::hooks::Install({ids::UpdateAnimationGraphManager, reinterpret_cast<void*>(&UpdateGraphs),
                                             reinterpret_cast<void**>(&originalUpdateGraphs)}, "Pip-Boy glance"))
            spdlog::info("Pip-Boy glance: installed");
    }

    bool HandleMapKey() {
        switch (phase.load()) {
        case Phase::Raising:
        case Phase::Up: Lower(); return true;
        case Phase::Lowering: return true;
        case Phase::Lowered: break;
        }
        const auto player = ReadPlayer();
        switch (OnPress(player)) {
        case Press::Nothing: {
            std::string why;
            for (const auto& [on, name] : {std::pair{player.dead, "dead"}, {player.ragdoll, "ragdoll"}, {player.cameraBusy, "camera"},
                     {player.dialogue, "dialogue"}, {player.furniture, "furniture"}, {player.scripted, "scripted"}, {player.aiming, "aiming"},
                     {player.reloading, "reloading"}, {player.attacking, "attacking"}, {player.controlsLocked, "controls locked"},
                     {player.noScreen, "no Pip-Boy screen"}, {player.powerArmor, "power armor"}, {player.pipboyOpen, "Pip-Boy open"},
                     {player.secondsSincePipboyClosed < kPipboyCloseSettleSecs, "Pip-Boy just closed"}})
                if (on) why += why.empty() ? name : std::string(", ") + name;
            spdlog::info("Pip-Boy glance: press ignored (the arm can't come up now: {})", why);
            return true;
        }
        case Press::Raise: return Raise(GlanceFor(player));
        }
        return true;
    }

    bool Raised() { return phase != Phase::Lowered; }

    bool Lowering() { return phase == Phase::Lowering; }

    bool OnButton(const RE::ButtonEvent& event) {
        if (!Raised()) return false;
        switch (const auto use = OnUserEvent(event.QUserEvent().c_str())) {
        case ButtonUse::Pass: return false;
        case ButtonUse::Block: return true;
        case ButtonUse::Lower:
        case ButtonUse::LowerAndPass:
            if (event.QJustPressed() && phase != Phase::Lowering) Lower();
            return use == ButtonUse::Lower;
        }
        return false;
    }

    void Reset() {
        if (phase.exchange(Phase::Lowered) == Phase::Lowered) return;
        inputLayer.reset();
        if (hudPushed) {
            RE::SendHUDMessage::PopHUDMode(RE::HUDModeType(kHudMode));
            hudPushed = false;
        }
        if (auto* renderer = ScreenRenderer()) {
            renderer->Disable();
            renderer->MainScreen_SetWorldAttached3D(nullptr);
        }
        DetachHologram();
        fusionui::Close(Surface::Get());
        if (auto* queue = RE::UIMessageQueue::GetSingleton()) queue->AddMessage(kMenuName, RE::UI_MESSAGE_TYPE::kHide);
        if (switchedFromThird) {
            switchedFromThird = false;
            if (auto* camera = RE::PlayerCamera::GetSingleton()) ReturnToThirdPerson(*camera);
        }
        spdlog::info("Pip-Boy glance: lowered");
    }
}
