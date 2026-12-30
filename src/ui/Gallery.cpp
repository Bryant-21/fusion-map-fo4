#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "fusionui/Kit.h"
#include "ui/Theme.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/UiText.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <format>

namespace fo76mm::ui {
    namespace {
        namespace theme = fo76mm::ui::theme;
        constexpr ImU32 kBackdrop = IM_COL32(5, 12, 17, 235);
        constexpr ImU32 kPanel = IM_COL32(0x11, 0x1B, 0x20, 0xFF);
        constexpr ImU32 kInset = IM_COL32(0x18, 0x26, 0x2B, 0xFF);
        constexpr ImU32 kCard = IM_COL32(0x20, 0x2E, 0x33, 0xFF);
        constexpr ImU32 kCardHot = IM_COL32(0x34, 0x46, 0x4B, 0xFF);
        constexpr ImU32 kImageBack = IM_COL32(0x09, 0x10, 0x14, 0xFF);
        constexpr ImU32 kError = IM_COL32(0xE9, 0xB2, 0x6C, 0xFF);
        constexpr ImGuiWindowFlags kPlain = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                            ImGuiWindowFlags_NoBackground;

        float Text(float cssPx) { return cssPx * fusionui::kit::TextScale(); }

        void Request(const nlohmann::json& request) { Native("fullScreenMapPhotoGallery", request.dump()); }

        std::string SourceLabel(const PhotoInfo& photo) {
            return photo.provenance == "camera"  ? i18n::Text("Confirmed ProSnap capture")
                   : photo.provenance == "steam" ? i18n::Text("Steam screenshot")
                                                 : i18n::Text("Existing Fallout 4 screenshot \xC2\xB7 camera source unverified");
        }

        bool Loaded(const UiState& s, const PhotoGalleryState& data) { return data.sequence > s.galleryOpenedAt; }

        std::string StatusText(const UiState& s, const PhotoGalleryState& data) {
            if (!Loaded(s, data)) return i18n::Text("Refreshing photos\xE2\x80\xA6");
            const auto count = data.photos.size();
            if (!data.error.empty()) return data.error;
            if (!data.available) return i18n::Text("Photo catalog is temporarily unavailable.");
            if (!count && !data.captureEnabled) return i18n::Text("Fallout 4 screenshot-to-file is disabled and no Steam screenshots were found.");
            if (!count) return i18n::Text("No matching Fallout 4 or Steam screenshots were found. Take a photo, then refresh.");
            return count == 1 ? i18n::Format("{} photo \xC2\xB7 originals remain in their source folders", count)
                              : i18n::Format("{} photos \xC2\xB7 originals remain in their source folders", count);
        }

        // ImGui text has no letter-spacing.
        void SpacedText(ImDrawList* list, ImFont* font, float size, ImVec2 at, ImU32 color, std::string_view text, float spacing) {
            // Whole UTF-8 sequences, so translated titles keep their non-ASCII letters.
            for (std::size_t i = 0; i < text.size();) {
                std::size_t length = 1;
                while (i + length < text.size() && (static_cast<unsigned char>(text[i + length]) & 0xC0) == 0x80) ++length;
                const auto* begin = text.data() + i;
                list->AddText(font, size, at, color, begin, begin + length);
                at.x += font->CalcTextSizeA(size, FLT_MAX, 0, begin, begin + length).x + spacing;
                i += length;
            }
        }

        void DrawCover(ImDrawList* list, const fusionui::Texture& texture, ImVec2 min, ImVec2 max) {
            const float box = (max.x - min.x) / (max.y - min.y);
            const float image = static_cast<float>(texture.width) / static_cast<float>(std::max(1, texture.height));
            ImVec2 uv0{0, 0}, uv1{1, 1};
            if (image > box) {
                const float keep = box / image;
                uv0.x = (1 - keep) / 2;
                uv1.x = 1 - uv0.x;
            } else {
                const float keep = image / box;
                uv0.y = (1 - keep) / 2;
                uv1.y = 1 - uv0.y;
            }
            list->AddImage(texture.Id(), min, max, uv0, uv1);
        }

        void CloseViewer(UiState& s) {
            if (s.galleryPhoto) s.galleryFocus = s.galleryPhoto->id;
            s.galleryPhoto.reset();
            s.galleryViewer.Release();
        }

        void OpenPhoto(UiState& s, const PhotoInfo& photo, const fusionui::FrameContext& frame) {
            s.galleryPhoto = photo;
            s.galleryViewer.Release();
            s.focusViewer = true;
            Request({{"op", "image"}, {"purpose", "viewer"}, {"requestId", ++s.galleryViewerRequest}, {"id", photo.id},
                     {"width", static_cast<int>(std::ceil(frame.width))}, {"height", static_cast<int>(std::ceil(frame.height))}});
        }

        void RequestList(UiState& s, const MapState& model) {
            if (!s.galleryAvailable) {
                s.galleryProbeAt = {};
                return;
            }
            s.galleryOpenedAt = model.photos->sequence;
            Request({{"op", "list"}});
        }

        // Thumbnails go to the LRU one at a time, the viewer image only for its latest request.
        void TakeImages(MapClient& client, UiState& s) {
            for (auto& image : MapModel::Get().TakePhotoImages()) {
                if (image.purpose == "viewer") {
                    if (!s.galleryPhoto || s.galleryPhoto->id != image.id || image.requestId != s.galleryViewerRequest || image.rgba.empty())
                        continue;
                    s.galleryViewer.Release();
                    s.galleryViewer = client.UploadRgba(image.width, image.height, image.rgba.data());
                    continue;
                }
                if (s.galleryPending == image.id) s.galleryPending.clear();
                auto texture = image.rgba.empty() ? fusionui::Texture{} : client.UploadRgba(image.width, image.height, image.rgba.data());
                if (texture) s.galleryThumbs.Put(image.id, texture);
                else s.galleryErrors[image.id] = image.error.empty() ? i18n::Text("Image unavailable") : image.error;
            }
            for (auto& texture : s.galleryThumbs.TakeEvicted()) texture.Release();
        }

        void Sync(UiState& s, const MapState& model) {
            // Both counters only grow, so their sum changes with either.
            if (const auto show = model.showCount + model.sessionResets; show != s.galleryShow) {
                s.galleryShow = show;
                if (s.galleryOpen) CloseGallery(s);
                s.galleryAvailable = false;
                s.gallerySeen = model.photos;
                s.galleryPending.clear();
                s.galleryProbeAt = {};
            }
            if (s.gallerySeen != model.photos) {
                s.gallerySeen = model.photos;
                if (model.photos->known) s.galleryAvailable = model.photos->providerAvailable;
                if (!s.galleryAvailable && s.galleryOpen) CloseGallery(s);
            }
            if (!s.galleryAvailable && Clock::now() >= s.galleryProbeAt) {
                s.galleryProbeAt = Clock::now() + std::chrono::seconds(1);
                Request({{"op", "status"}});
            }
            const auto& data = *model.photos;
            if (s.galleryOpen && Loaded(s, data) && s.galleryListSeen != data.sequence) {
                s.galleryListSeen = data.sequence;
                s.galleryErrors.clear();
                if (!data.photos.empty()) s.galleryFocus = data.photos.front().id;
            }
        }

        bool Card(UiState& s, const PhotoInfo& photo, float width, bool pad, bool canFocus) {
            const auto& fonts = theme::Fonts();
            const float padding = Text(7), nameSize = Text(17), sourceSize = Text(13);
            const float imageW = width - 2 * padding, imageH = imageW * 9 / 16;
            const float height = padding + imageH + Text(8) + nameSize + Text(3) + sourceSize + padding;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            ImGui::PushID(photo.id.c_str());
            const bool pressed = ImGui::InvisibleButton("##photo", {width, height}, ImGuiButtonFlags_EnableNav);
            if (canFocus && s.galleryFocus == photo.id) {
                ImGui::FocusItem();
                ImGui::SetNavCursorVisible(pad);
                s.galleryFocus.clear();
            }
            const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
            ImGui::PopID();

            auto* list = ImGui::GetWindowDrawList();
            const ImVec2 max{at.x + width, at.y + height};
            list->AddRectFilled(at, max, theme::Fill(hot ? kCardHot : kCard, hot));
            list->AddRect(at, max, hot ? fusionui::kit::Accent() : theme::Edge(), 0, 0, 2);
            const ImVec2 imageMin{at.x + padding, at.y + padding}, imageMax{imageMin.x + imageW, imageMin.y + imageH};
            list->AddRectFilled(imageMin, imageMax, kImageBack);
            if (const auto* texture = s.galleryThumbs.Get(photo.id)) {
                DrawCover(list, *texture, imageMin, imageMax);
            } else if (const auto error = s.galleryErrors.find(photo.id); error != s.galleryErrors.end()) {
                const float size = Text(16);
                const ImVec2 extent = fonts.bold->CalcTextSizeA(size, FLT_MAX, imageW - 2 * padding, error->second.c_str());
                list->AddText(fonts.bold, size, {imageMin.x + (imageW - extent.x) / 2, imageMin.y + (imageH - extent.y) / 2}, theme::WarningInk(kError),
                              error->second.c_str(), nullptr, imageW - 2 * padding);
            }
            float y = imageMax.y + Text(8);
            ImGui::PushFont(fonts.bold, nameSize);
            const auto name = photo.name.empty() ? i18n::Text("Screenshot") : photo.name;
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Ink());
            ImGui::RenderTextEllipsis(list, {imageMin.x, y}, {imageMax.x, y + nameSize}, imageMax.x, name.c_str(), nullptr, nullptr);
            ImGui::PopFont();
            y += nameSize + Text(3);
            ImGui::PushFont(fonts.regular, sourceSize);
            ImGui::PushStyleColor(ImGuiCol_Text, theme::Secondary());
            const auto source = SourceLabel(photo);
            ImGui::RenderTextEllipsis(list, {imageMin.x, y}, {imageMax.x, y + sourceSize}, imageMax.x, source.c_str(), nullptr, nullptr);
            ImGui::PopStyleColor(2);
            ImGui::PopFont();
            return pressed;
        }

        void DrawGrid(UiState& s, const MapState& model, const fusionui::FrameContext& frame) {
            const auto& fonts = theme::Fonts();
            const auto& data = *model.photos;
            const float vw = frame.width / 100, vh = frame.height / 100;
            const bool pad = frame.device == fusionui::Device::Gamepad;
            const ImVec2 panelMin{4 * vw, 4 * vh}, panelMax{96 * vw, 96 * vh};

            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({frame.width, frame.height});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
            ImGui::Begin("##photoGalleryBackdrop", nullptr, kPlain | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
            ImGui::PopStyleVar();
            {
                auto* list = ImGui::GetWindowDrawList();
                list->AddRectFilled({0, 0}, {frame.width, frame.height}, kBackdrop);
                const std::string hints = fusionui::kit::ActiveDevice() == FUSIONUI_DEVICE_GAMEPAD ? i18n::Text("A) OPEN      B) BACK      D-PAD) BROWSE") : i18n::Text("ENTER) OPEN      ESC) BACK      ARROWS) BROWSE");
                const float size = Text(16);
                const ImVec2 extent = fonts.bold->CalcTextSizeA(size, FLT_MAX, 0, hints.c_str());
                list->AddText(fonts.bold, size, {(frame.width - extent.x) / 2, panelMax.y + (4 * vh - extent.y) / 2}, theme::Secondary(), hints.c_str());
            }
            ImGui::End();

            const float padX = Text(34), padY = Text(28);
            ImGui::SetNextWindowPos(panelMin);
            ImGui::SetNextWindowSize({panelMax.x - panelMin.x, panelMax.y - panelMin.y});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {padX, padY});
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {Text(10), Text(10)});
            if (ImGui::Begin("##photoGalleryPanel", nullptr, kPlain)) {
                ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
                const bool canFocus = !ImGui::IsWindowAppearing();
                auto* list = ImGui::GetWindowDrawList();
                list->AddRectFilled(panelMin, panelMax, theme::Fill(kPanel));
                list->AddRect({panelMin.x + 4.5F, panelMin.y + 4.5F}, {panelMax.x - 4.5F, panelMax.y - 4.5F}, theme::Fill(kInset, true), 0, 0, 5);
                list->AddRect(panelMin, panelMax, theme::Edge(), 0, 0, 2);

                const ImVec2 origin = ImGui::GetCursorScreenPos();
                const float kicker = Text(14), title = Text(42);
                SpacedText(list, fonts.bold, kicker, origin, fusionui::kit::Accent(), i18n::Text("PHOTOMODE"), Text(5));
                SpacedText(list, fonts.bold, title, {origin.x, origin.y + kicker + Text(2)}, theme::Gold(), i18n::Text("Photo Gallery"), Text(3));
                const float headerH = kicker + Text(2) + title;

                ImGui::PushFont(fonts.bold, Text(18));
                const float buttonH = Text(40), refreshW = Text(110);
                const float right = ImGui::GetContentRegionMax().x;
                ImGui::SetCursorPos({right - refreshW - Text(10) - buttonH, padY});
                if (theme::Button(i18n::Text("Refresh").c_str(),{refreshW, buttonH})) RequestList(s, model);
                ImGui::SameLine();
                if (theme::Button("\xC3\x97##close", {buttonH, buttonH})) CloseGallery(s);
                ImGui::PopFont();

                const float ruleY = origin.y + std::max(headerH, buttonH) + Text(14);
                list->AddLine({origin.x, ruleY}, {origin.x + right - padX, ruleY}, fusionui::kit::Accent(), Text(3));
                ImGui::SetCursorScreenPos({origin.x, ruleY + Text(18)});
                ImGui::PushFont(fonts.regular, Text(17));
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(theme::Secondary()), "%s", StatusText(s, data).c_str());
                ImGui::PopFont();
                ImGui::Dummy({0, Text(6)});

                const float gap = Text(18);
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {gap, gap});
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Text(2), Text(2)});
                if (ImGui::BeginChild("##photoGalleryGrid", {0, 0}, ImGuiChildFlags_NavFlattened | ImGuiChildFlags_AlwaysUseWindowPadding,
                                      ImGuiWindowFlags_NoBackground)) {
                    const int columns = frame.width <= 1280 ? 3 : 4;
                    const float width = (ImGui::GetContentRegionAvail().x - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
                    const float top = ImGui::GetWindowPos().y, bottom = top + ImGui::GetWindowHeight(), reach = bottom - top;
                    std::vector<const PhotoInfo*> wanted;
                    if (Loaded(s, data))
                        for (std::size_t i = 0; i < data.photos.size(); ++i) {
                            const auto& photo = data.photos[i];
                            if (i % columns) ImGui::SameLine();
                            const float y = ImGui::GetCursorScreenPos().y;
                            if (Card(s, photo, width, pad, canFocus)) OpenPhoto(s, photo, frame);
                            if (y + ImGui::GetItemRectSize().y >= top - reach && y <= bottom + reach && !s.galleryThumbs.Contains(photo.id) &&
                                !s.galleryErrors.contains(photo.id))
                                wanted.push_back(&photo);
                        }
                    if (s.galleryPending.empty() && !s.galleryPhoto && !wanted.empty()) {
                        s.galleryPending = wanted.front()->id;
                        Request({{"op", "image"}, {"purpose", "thumbnail"}, {"id", s.galleryPending}, {"width", 420}, {"height", 250}});
                    }
                }
                ImGui::EndChild();
                ImGui::PopStyleVar(2);
            }
            ImGui::End();
            ImGui::PopStyleVar(2);
        }

        void DrawViewer(UiState& s, const fusionui::FrameContext& frame) {
            const auto& fonts = theme::Fonts();
            const auto& photo = *s.galleryPhoto;
            ImGui::SetNextWindowPos({0, 0});
            ImGui::SetNextWindowSize({frame.width, frame.height});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {Text(18), Text(18)});
            if (ImGui::Begin("##photoViewer", nullptr, kPlain)) {
                ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
                auto* list = ImGui::GetWindowDrawList();
                list->AddRectFilled({0, 0}, {frame.width, frame.height}, IM_COL32_BLACK);
                // The full-size decode replaces the thumbnail once it arrives.
                const fusionui::Texture* texture = s.galleryViewer ? &s.galleryViewer : s.galleryThumbs.Get(photo.id);
                const float w = static_cast<float>(texture ? texture->width : photo.width > 0 ? photo.width : static_cast<int>(frame.width));
                const float h = static_cast<float>(texture ? texture->height : photo.height > 0 ? photo.height : static_cast<int>(frame.height));
                const float scale = std::min(frame.width / std::max(1.0F, w), frame.height / std::max(1.0F, h));
                const ImVec2 size{std::round(w * scale), std::round(h * scale)};
                const ImVec2 min{(frame.width - size.x) / 2, (frame.height - size.y) / 2};
                if (texture) list->AddImage(texture->Id(), min, {min.x + size.x, min.y + size.y});

                const float nameSize = Text(20), caption = nameSize + 2 * Text(18);
                const ImU32 clear = IM_COL32(0, 0, 0, 0), shade = IM_COL32(0, 0, 0, 209);
                list->AddRectFilledMultiColor({0, frame.height - caption}, {frame.width, frame.height}, clear, clear, shade, shade);
                const auto name = photo.name.empty() ? i18n::Text("Screenshot") : photo.name;
                list->AddText(fonts.bold, nameSize, {Text(18), frame.height - Text(18) - nameSize}, theme::Ink(), name.c_str());
                const auto source = SourceLabel(photo);
                const float sourceSize = Text(17);
                const ImVec2 extent = fonts.regular->CalcTextSizeA(sourceSize, FLT_MAX, 0, source.c_str());
                list->AddText(fonts.regular, sourceSize, {frame.width - Text(18) - extent.x, frame.height - Text(18) - sourceSize}, theme::Secondary(),
                              source.c_str());

                ImGui::PushFont(fonts.bold, Text(16));
                const ImVec2 label = ImGui::CalcTextSize(i18n::Text("Back to gallery").c_str());
                const ImVec2 button{label.x + Text(24), label.y + Text(14)};
                const ImVec2 at = ImGui::GetCursorScreenPos();
                list->AddRectFilled(at, {at.x + button.x, at.y + button.y}, theme::Fill(IM_COL32(7, 12, 14, 184)));
                list->AddRect(at, {at.x + button.x, at.y + button.y}, theme::Fo76() ? IM_COL32(215, 223, 220, 115) : theme::Edge());
                ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, {.5F, .5F});
                if (theme::Button(i18n::Text("Back to gallery").c_str(), button)) CloseViewer(s);
                ImGui::PopStyleVar();
                if (s.focusViewer && !ImGui::IsWindowAppearing()) {
                    ImGui::SetKeyboardFocusHere(-1);
                    ImGui::SetNavCursorVisible(frame.device == fusionui::Device::Gamepad);
                    s.focusViewer = false;
                }
                ImGui::PopFont();
            }
            ImGui::End();
            ImGui::PopStyleVar();
        }
    }

    bool OpenGallery(UiState& s, const MapState& model) {
        if (model.nuke->active || !s.galleryAvailable) {
            s.galleryProbeAt = {};
            return false;
        }
        CloseMissions(s);
        s.menu.reset();
        s.options = s.activityPanel = s.pinList = s.resultsOpen = false;
        s.pinEdit.reset();
        CloseActivityCard(s);
        CloseViewer(s);
        s.galleryFocus.clear();
        s.galleryOpen = true;
        RequestList(s, model);
        return true;
    }

    void OpenPhotoMode(const UiState& s, const MapState& model) {
        if (model.nuke->active || !s.galleryAvailable) return;
        Request({{"op", "photoMode"}});
    }

    void CloseGallery(UiState& s) {
        if (!s.galleryOpen) return;
        CloseViewer(s);
        s.galleryFocus.clear();
        s.galleryOpen = false;
        s.galleryPending.clear();
        ImGui::SetWindowFocus(nullptr);
    }

    void BackGallery(UiState& s) {
        if (s.galleryPhoto) CloseViewer(s);
        else CloseGallery(s);
    }

    void DrawGallery(MapClient& client, const fusionui::FrameContext& frame) {
        auto& s = client.State();
        const auto& model = client.Model();
        TakeImages(client, s);
        Sync(s, model);
        if (!s.galleryOpen) return;
        if (model.nuke->active) {
            CloseGallery(s);
            return;
        }
        if (s.galleryPhoto) DrawViewer(s, frame);
        else DrawGrid(s, model, frame);
    }
}
