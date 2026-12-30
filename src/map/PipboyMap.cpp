#include "pch.h"
#include "map/PipboyMap.h"

#include "Config.h"
#include "GameIDs.h"
#include "Paths.h"
#include "map/MapBridge.h"
#include "map/PipboyInputPolicy.h"
#include "map/PipboyPagePolicy.h"
#include "ui/MapClient.h"
#include "ui/Shortcuts.h"
#include "ui/Views.h"
#include "client/ClientRuntime.h"
#include "core/InputTranslate.h"
#include "fusionframework/Config.h"
#include "fusionframework/InputHandlers.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <atomic>
#include <cmath>
#include <fstream>
#include <mutex>
#include <optional>
#include <vector>

namespace fo76mm::pipboy {
    namespace {
        using Microsoft::WRL::ComPtr;
        using Value = Scaleform::GFx::Value;

        // FSM's full map UI is laid out for this texture height.
        constexpr UINT kTextureHeight = 900;
        // shortcut: the WorldMapMask_mc aspect when the map page isn't registered yet; measure it if the
        // first open ever lands before RegisterMap.
        constexpr double kDefaultAspect = 1.6;

        std::optional<double> Number(const Value& object, const char* name) {
            Value value;
            if (!object.IsObject() || !object.GetMember(name, &value)) return std::nullopt;
            // The Pip-Boy's DataObj holds uints (CurrentPage, CurrentTab); IsNumber() is doubles only.
            double number;
            if (value.IsNumber()) number = value.GetNumber();
            else if (value.IsUInt()) number = value.GetUInt();
            else if (value.IsInt()) number = value.GetInt();
            else return std::nullopt;
            return std::isfinite(number) ? std::optional(number) : std::nullopt;
        }

        // A write redraws the clip even when nothing moved.
        void Place(Value& object, const char* name, double wanted, double step) {
            if (pipboy_page::Stale(Number(object, name), wanted, step)) object.SetMember(name, Value(wanted));
        }

        void Switch(Value& object, const char* name, bool wanted) {
            Value current;
            if (!object.GetMember(name, &current) || !current.IsBoolean() || current.GetBoolean() != wanted)
                object.SetMember(name, Value(wanted));
        }

        class EmbeddedMap final : public fusionui::Client, public RE::BSTEventSink<RE::MenuOpenCloseEvent> {
        public:
            static EmbeddedMap& Get() {
                // The engine owns references into this client until process shutdown.
                static auto* instance = new EmbeddedMap;
                return *instance;
            }

            void Prepare(RE::PipboyMapMenu& menu) {
                if (!fusionui::Available() || MapBridge::Get().IsOpen()) return;
                if (!prepared_) {
                    if (!MapBridge::Get().PreparePipboyMap()) return;
                    double aspect = kDefaultAspect;
                    Value mask;
                    if (menu.mapPageObj.IsObject() && menu.mapPageObj.GetMember("WorldMapMask_mc", &mask)) {
                        const auto w = Number(mask, "width"), h = Number(mask, "height");
                        if (w && h && *w > 0 && *h > 0) aspect = *w / *h;
                    }
                    const auto width = static_cast<UINT>(std::round(kTextureHeight * aspect));
                    if (!CreateTexture(width, kTextureHeight)) return;
                    prepared_ = true;
                    centeredQuest_ = centeredMarker_ = 0;
                    // Debug: save a settled frame of each Pip-Boy opening to compare with a screenshot of the Pip-Boy.
                    captureIn_ = Config().showDebugToggles ? 90 : 0;
                    fusionui::Open(*this);
                    spdlog::info("Pip-Boy map: prepared ({}x{})", width, kTextureHeight);
                }
                if (menu.worldMapTexture.gamebryoTexture.get() != texture_.get()) {
                    using SetTexture = bool (*)(RE::BSScaleformExternalTexture*, RE::NiTexture*);
                    static REL::Relocation<SetTexture> setTexture{ids::ExternalTextureSetTexture};
                    const bool registered = setTexture(&menu.worldMapTexture, texture_.get());
                    spdlog::info("Pip-Boy map: registered WorldMap texture={}", registered);
                }
                CenterShownMarker(menu);
            }

            // Game thread, around every Pip-Boy advance: the stock world map holder keeps our texture over its
            // mask without moving, its input and markers off; the cursor is read in texture pixels.
            void ConfigurePage(RE::PipboyMenu& pipboy) {
                auto& menu = pipboy.mapMenuObj;
                if (!prepared_ || menu.worldMapTexture.gamebryoTexture.get() != texture_.get() || !menu.mapPageObj.IsObject() ||
                    Number(pipboy.dataObj, "CurrentPage") != pipboy_page::kMapPage ||
                    Number(pipboy.dataObj, "CurrentTab") != pipboy_page::kWorldTab) {
                    SetActive(false);
                    return;
                }
                Value holder, markers, textures, mask;
                if (!menu.mapPageObj.GetMember("WorldMapHolder_mc", &holder) || !holder.IsObject()) return;
                Switch(holder, "disableInput", true);
                if (holder.GetMember("MarkerHolder_mc", &markers) && markers.IsObject()) Switch(markers, "visible", false);
                if (!holder.GetMember("TextureHolder_mc", &textures) || !textures.IsObject() ||
                    !menu.mapPageObj.GetMember("WorldMapMask_mc", &mask) || !mask.IsObject()) {
                    SetActive(false);
                    return;
                }
                const auto maskX = Number(mask, "x"), maskY = Number(mask, "y"), maskW = Number(mask, "width"), maskH = Number(mask, "height");
                const auto texX = Number(textures, "x"), texY = Number(textures, "y"), texW = Number(textures, "width"),
                           texH = Number(textures, "height"), texScaleX = Number(textures, "scaleX"), texScaleY = Number(textures, "scaleY");
                if (!maskX || !maskY || !maskW || !maskH || !texX || !texY || !texW || !texH || *texW <= 0 || *texH <= 0) {
                    SetActive(false);
                    return;
                }
                const double sx = *maskW / *texW, sy = *maskH / *texH;
                Place(holder, "scaleX", sx, pipboy_page::kScaleStep);
                Place(holder, "scaleY", sy, pipboy_page::kScaleStep);
                Place(holder, "x", *maskX - *texX * sx, pipboy_page::kPositionStep);
                Place(holder, "y", *maskY - *texY * sy, pipboy_page::kPositionStep);
                // TextureHolder_mc's own units: the loaded image, at whatever size the loader gave it.
                const double localW = *texW / (texScaleX && *texScaleX != 0 ? *texScaleX : 1.0);
                const double localH = *texH / (texScaleY && *texScaleY != 0 ? *texScaleY : 1.0);
                const auto mouseX = Number(textures, "mouseX"), mouseY = Number(textures, "mouseY");
                if (mouseX && mouseY) {
                    std::scoped_lock lock(inputMutex_);
                    cursorX_ = static_cast<float>(*mouseX * width_ / localW);
                    cursorY_ = static_cast<float>(*mouseY * height_ / localH);
                }
                // The counter is up while the perk chart, a book, a terminal or the console lies over the Pip-Boy.
                SetActive(!pipboy.disableInputCounter && !pipboy.showingModalMessage && !pipboy.pipboyHiddenByAnotherMenu);
            }

            void Draw(const fusionui::FrameContext& frame) override {
                std::scoped_lock lock(mutex_);
                if (!destination_) return;
                if (!target_) {
                    D3D11_TEXTURE2D_DESC desc{};
                    destination_->GetDesc(&desc);
                    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                    if (FAILED(frame.d3d->CreateTexture2D(&desc, nullptr, &target_)) ||
                        FAILED(frame.d3d->CreateRenderTargetView(target_.Get(), nullptr, &targetView_))) {
                        spdlog::error("Pip-Boy map: cannot create render target");
                        destination_.Reset();
                        target_.Reset();
                        return;
                    }
                }
                ID3D11RenderTargetView* previous[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
                ComPtr<ID3D11DepthStencilView> depth;
                frame.context->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, previous, &depth);
                auto* view = targetView_.Get();
                frame.context->OMSetRenderTargets(1, &view, nullptr);
                constexpr float clear[]{0, 0, 0, 1};
                frame.context->ClearRenderTargetView(view, clear);
                if (toggleSupplyLines_.exchange(false)) {
                    auto preferences = *MapModel::Get().Snapshot().preferences;
                    preferences.showSupplyLines = !preferences.showSupplyLines;
                    ui::SavePreferences(map_.State(), preferences);
                }

                FUSIONUI_Frame output{};
                output.size = sizeof(output);
                output.displayWidth = static_cast<float>(width_);
                output.displayHeight = static_cast<float>(height_);
                output.deltaSeconds = frame.deltaSeconds;
                output.device = frame.d3d;
                output.context = frame.context;
                std::vector<FUSIONUI_Event> events;
                {
                    std::scoped_lock input(inputMutex_);
                    events.swap(pending_);
                    output.cursorX = active_ ? cursorX_ : -1.0F;
                    output.cursorY = active_ ? cursorY_ : -1.0F;
                    output.activeDevice = device_;
                    output.focused = active_ ? 1u : 0u;
                }
                output.events = events.data();
                output.eventCount = static_cast<std::uint32_t>(events.size());
                runtime_.Render(output);
                const auto& published = map_.State().pipboyInput;
                typing_ = published.typing;
                back_ = published.back;
                navigating_ = published.navigating;
                binding_ = published.binding;

                frame.context->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, previous, depth.Get());
                for (auto* previousView : previous) if (previousView) previousView->Release();
                frame.context->CopyResource(destination_.Get(), target_.Get());
                if (!rendered_) {
                    rendered_ = true;
                    spdlog::info("Pip-Boy map: first frame copied to WorldMap");
                }
                if (captureIn_ > 0 && --captureIn_ == 0) SaveFrame(frame);
            }

            void OnDeviceLost() override {
                std::scoped_lock lock(mutex_);
                runtime_.DeviceLost();
                targetView_.Reset();
                target_.Reset();
            }

            RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent& event,
                                                  RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override {
                if (event.menuName != RE::PipboyMenu::MENU_NAME) return RE::BSEventNotifyControl::kContinue;
                auto* capture = static_cast<RE::BSInputEventUser*>(&capture_);
                // First in MenuControls, so a button the map takes never reaches the Pip-Boy.
                if (event.opening) fusionframework::input::RegisterFront(capture);
                else fusionframework::input::Unregister(capture);
                if (event.opening) {
                    // The translator switches device on input only; a full stick tilt or a long mouse move it never
                    // reports starts it on the device the game is using.
                    std::scoped_lock lock(inputMutex_);
                    std::vector<FUSIONUI_Event> unused;
                    if (fusionui::ActiveDevice() == fusionui::Device::Gamepad)
                        translator_.Feed({fusionui::core::RawKind::Thumbstick, fusionui::core::RawDevice::Gamepad, RE::ThumbstickEvent::kLeft, 0, 0, 1, 0, 0}, unused);
                    else
                        translator_.Feed({fusionui::core::RawKind::MouseMove, fusionui::core::RawDevice::Mouse, 0, 0, 0, 100, 0, 0}, unused);
                    device_ = translator_.ActiveDevice();
                } else {
                    SetActive(false);
                    prepared_ = false;
                    fusionui::Close(*this);
                    MapBridge::Get().ClosePipboyMap();
                }
                return RE::BSEventNotifyControl::kContinue;
            }

        private:
            // Pip-Boy input on the world map tab: FSM takes the buttons its map uses and leaves the Pip-Boy's own
            // (pages, local map, Tab, B with no panel open) to the game.
            class Capture final : public RE::BSInputEventUser {
            public:
                explicit Capture(EmbeddedMap& map) : map_(map) {}

                bool ShouldHandleEvent(const RE::InputEvent* event) override { return event && map_.active_; }

                void OnButtonEvent(const RE::ButtonEvent* event) override {
                    if (event->disabled) return;
                    // Show Caravans (C / LB) only reaches the game's map, which ours covers.
                    if (event->QJustPressed() && event->QUserEvent() == "LShoulder") map_.toggleSupplyLines_ = true;
                    const auto code = static_cast<std::uint32_t>(event->idCode);
                    const auto device = Device(event->device.get());
                    const int key = event->device == RE::INPUT_DEVICE::kGamepad ? fusionui::keys::FromGamepadMask(code)
                                    : event->device == RE::INPUT_DEVICE::kKeyboard ? static_cast<int>(code) : 0;
                    const auto route = pipboy_input::RouteButton(PolicyDevice(device), code, event->value > 0.0F, map_.CursorOnMap(),
                                                                 {map_.typing_, map_.back_, map_.navigating_, map_.binding_},
                                                                 ui::shortcuts::PipboyTakes(key, event->value > 0.0F ? fusionui::keys::HeldPadButton(fusionui::keys::HeldModifiers()) : -1));
                    if (route.forward) map_.Feed({fusionui::core::RawKind::Button, device, code, event->value, event->heldDownSecs, 0, 0, 0});
                    if (route.consume) const_cast<RE::ButtonEvent*>(event)->disabled = true;
                }

                void OnThumbstickEvent(const RE::ThumbstickEvent* event) override {
                    if (event->disabled) return;
                    map_.Feed({fusionui::core::RawKind::Thumbstick, fusionui::core::RawDevice::Gamepad, static_cast<std::uint32_t>(event->idCode),
                               0, 0, event->xValue, event->yValue, 0});
                    // The left stick keeps moving the Pip-Boy's cursor; the right stick zooms the map.
                    if (event->idCode == RE::ThumbstickEvent::kRight) const_cast<RE::ThumbstickEvent*>(event)->disabled = true;
                }

                void OnMouseMoveEvent(const RE::MouseMoveEvent* event) override {
                    map_.Feed({fusionui::core::RawKind::MouseMove, fusionui::core::RawDevice::Mouse, 0, 0, 0,
                               static_cast<float>(event->mouseInputX), static_cast<float>(event->mouseInputY), 0});
                }

                void OnCharacterEvent(const RE::CharacterEvent* event) override {
                    if (!map_.typing_) return;
                    map_.Feed({fusionui::core::RawKind::Character, fusionui::core::RawDevice::Keyboard, 0, 0, 0, 0, 0, event->charCode});
                    const_cast<RE::CharacterEvent*>(event)->handled = RE::InputEvent::HANDLED_RESULT::kStop;
                }

            private:
                static fusionui::core::RawDevice Device(RE::INPUT_DEVICE device) {
                    switch (device) {
                    case RE::INPUT_DEVICE::kKeyboard: return fusionui::core::RawDevice::Keyboard;
                    case RE::INPUT_DEVICE::kMouse: return fusionui::core::RawDevice::Mouse;
                    case RE::INPUT_DEVICE::kGamepad: return fusionui::core::RawDevice::Gamepad;
                    default: return fusionui::core::RawDevice::Other;
                    }
                }

                static pipboy_input::Device PolicyDevice(fusionui::core::RawDevice device) {
                    switch (device) {
                    case fusionui::core::RawDevice::Keyboard: return pipboy_input::Device::Keyboard;
                    case fusionui::core::RawDevice::Mouse: return pipboy_input::Device::Mouse;
                    case fusionui::core::RawDevice::Gamepad: return pipboy_input::Device::Gamepad;
                    default: return pipboy_input::Device::Other;
                    }
                }

                EmbeddedMap& map_;
            };

            void Feed(const fusionui::core::RawInput& input) {
                std::scoped_lock lock(inputMutex_);
                translator_.Feed(input, pending_);
                device_ = translator_.ActiveDevice();
            }

            bool CursorOnMap() {
                std::scoped_lock lock(inputMutex_);
                return cursorX_ >= 0 && cursorY_ >= 0 && cursorX_ < static_cast<float>(width_) && cursorY_ < static_cast<float>(height_);
            }

            void SetActive(bool active) {
                std::scoped_lock lock(inputMutex_);
                if (active_ && !active) translator_.ReleaseAll(pending_);
                if (active_ != active)
                    spdlog::info("Pip-Boy map: input {} (cursor {:.0f},{:.0f} of {}x{})", active ? "on" : "off", cursorX_, cursorY_, width_, height_);
                active_ = active;
            }

            // The Pip-Boy's "Show on Map" (Data > Quests, Workshops) centres the map on that marker.
            void CenterShownMarker(const RE::PipboyMapMenu& menu) {
                const auto shown = [](std::uint32_t id) { return id != 0 && id != 0xFFFFFFFF; };
                if (menu.centeredQuestMarkerID != centeredQuest_) {
                    centeredQuest_ = menu.centeredQuestMarkerID;
                    if (shown(centeredQuest_)) MapModel::Get().Apply("centerMarker", "a" + std::to_string(centeredQuest_) + "_");
                }
                if (menu.centeredMapMarkerID != centeredMarker_) {
                    centeredMarker_ = menu.centeredMapMarkerID;
                    if (shown(centeredMarker_)) MapModel::Get().Apply("centerMarker", std::format("{:X}", centeredMarker_ & 0xFFFFFFu));
                }
            }

            void SaveFrame(const fusionui::FrameContext& frame) {
                D3D11_TEXTURE2D_DESC desc{};
                target_->GetDesc(&desc);
                desc.Usage = D3D11_USAGE_STAGING;
                desc.BindFlags = 0;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                desc.MiscFlags = 0;
                ComPtr<ID3D11Texture2D> staging;
                D3D11_MAPPED_SUBRESOURCE mapped{};
                if (desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM || FAILED(frame.d3d->CreateTexture2D(&desc, nullptr, &staging))) return;
                frame.context->CopyResource(staging.Get(), target_.Get());
                if (FAILED(frame.context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return;
                std::array<std::uint32_t, 32> header{0x20534444, 124, 0x100F, desc.Height, desc.Width, desc.Width * 4};
                header[19] = 32; header[20] = 0x41; header[22] = 32;
                header[23] = 0xFF; header[24] = 0xFF00; header[25] = 0xFF0000; header[26] = 0xFF000000; header[27] = 0x1000;
                const auto path = paths::data_dir() / "pipboy-map-capture.dds";
                std::ofstream out(path, std::ios::binary | std::ios::trunc);
                out.write(reinterpret_cast<const char*>(header.data()), sizeof(header));
                for (UINT row = 0; row < desc.Height; ++row)
                    out.write(static_cast<const char*>(mapped.pData) + row * mapped.RowPitch, desc.Width * 4);
                frame.context->Unmap(staging.Get(), 0);
                spdlog::info("Pip-Boy map: captured {}x{} frame to {}", desc.Width, desc.Height, fusionframework::config::Utf8(path));
            }

            bool CreateTexture(UINT width, UINT height) {
                std::scoped_lock lock(mutex_);
                if (texture_ && destination_ && width_ == width && height_ == height) return true;
                auto* data = RE::BSGraphics::GetRendererData();
                if (!data) return false;
                auto* renderer = reinterpret_cast<RE::BSGraphics::Renderer*>(reinterpret_cast<std::byte*>(data) -
                                                                                  offsetof(RE::BSGraphics::Renderer, data));
                using CreateNi = RE::NiTexture* (*)(const RE::BSFixedString&, bool, bool);
                using CreateNative = RE::BSGraphics::Texture* (*)(RE::BSGraphics::Renderer*, UINT, UINT);
                static REL::Relocation<CreateNi> createNi{ids::NiTextureCreateEmpty};
                static REL::Relocation<CreateNative> createNative{ids::RendererCreateEmptyTexture};
                RE::NiPointer<RE::NiTexture> texture{createNi(RE::BSFixedString("WorldMap"), false, false)};
                if (!texture) return false;
                texture->rendererTexture = createNative(renderer, width, height);
                if (!texture->rendererTexture) return false;
                // BSGraphics::Texture starts with its SRV in OG and NG/AE (see docs/PIPBOY_MAP.md).
                auto* srv = *reinterpret_cast<ID3D11ShaderResourceView**>(texture->rendererTexture);
                if (!srv) return false;
                ComPtr<ID3D11Resource> resource;
                srv->GetResource(&resource);
                ComPtr<ID3D11Texture2D> destination;
                if (FAILED(resource.As(&destination))) return false;
                texture_ = std::move(texture);
                destination_ = std::move(destination);
                targetView_.Reset();
                target_.Reset();
                width_ = width;
                height_ = height;
                rendered_ = false;
                return true;
            }

            ui::MapClient map_{ui::MapClient::View::Pipboy};
            fusionui::client::ClientRuntime runtime_{map_, "B21_PipboyMapSurface", false, false};
            std::mutex mutex_;
            RE::NiPointer<RE::NiTexture> texture_;
            ComPtr<ID3D11Texture2D> destination_, target_;
            ComPtr<ID3D11RenderTargetView> targetView_;
            UINT width_{}, height_{};
            bool prepared_{}, rendered_{};
            std::atomic<int> captureIn_{};
            std::uint32_t centeredQuest_{}, centeredMarker_{};

            // Game thread writes, render thread reads (and the reverse for the map's published wants).
            Capture capture_{*this};
            std::mutex inputMutex_;
            fusionui::core::InputTranslator translator_;
            std::vector<FUSIONUI_Event> pending_;
            float cursorX_{-1}, cursorY_{-1};
            std::uint32_t device_{FUSIONUI_DEVICE_KEYBOARD_MOUSE};
            std::atomic<bool> active_{}, typing_{}, back_{}, navigating_{}, binding_{}, toggleSupplyLines_{};
        };

        REL::Relocation<void (*)(RE::PipboyMapMenu*)> updateData;
        REL::Relocation<void (*)(RE::PipboyMenu*, float, std::uint64_t)> advanceMovie;

        void UpdateData(RE::PipboyMapMenu* menu) {
            EmbeddedMap::Get().Prepare(*menu);
            updateData(menu);
        }

        void AdvanceMovie(RE::PipboyMenu* menu, float delta, std::uint64_t time) {
            EmbeddedMap::Get().ConfigurePage(*menu);
            advanceMovie(menu, delta, time);
            EmbeddedMap::Get().ConfigurePage(*menu);
        }
    }

    void Install() {
        auto& client = EmbeddedMap::Get();
        fusionui::Register(client, {"B21_PipboyMap", false, false, false, false});
        RE::UI::GetSingleton()->RegisterSink<RE::MenuOpenCloseEvent>(&client);
        REL::Relocation<std::uintptr_t> mapTable{RE::VTABLE::PipboyMapMenu[0]};
        REL::Relocation<std::uintptr_t> menuTable{RE::VTABLE::PipboyMenu[0]};
        updateData = mapTable.write_vfunc(0x02, UpdateData);
        advanceMovie = menuTable.write_vfunc(0x04, AdvanceMovie);
        spdlog::info("Pip-Boy map: interactive map installed");
    }
}
