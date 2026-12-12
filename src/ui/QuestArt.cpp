#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/Views.h"

#include "map/SwfMovie.h"
#include "ui/MapClient.h"
#include "ui/NativeDispatch.h"
#include "ui/Theme.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>

namespace fo76mm::ui {
    std::shared_ptr<const swf::Movie> QuestArtFor(UiState& s, const MapState& model, const std::string& path) {
        if (!model.preferences->questArt || path.empty()) return nullptr;
        if (model.questArt && model.questArt->path == path) return model.questArt->movie;
        if (const auto now = Clock::now(); s.questArtAsked != path || now >= s.questArtRetry) {
            s.questArtAsked = path;
            s.questArtRetry = now + std::chrono::seconds(2);
            Native("fullScreenMapQuestArt", path);
        }
        return nullptr;
    }

    void DrawQuestArt(MapClient& client, const std::shared_ptr<const swf::Movie>& movie, float width) {
        // Redrawn on the CPU for every frame of the movie, so a large one is scaled up instead.
        constexpr float kMaxDetail = 360;
        auto& s = client.State();
        const auto bounds = movie->Bounds();
        const float aspect = (bounds.y1 - bounds.y0) / (bounds.x1 - bounds.x0);
        const ImVec2 size = aspect > 1 ? ImVec2{width / aspect, width} : ImVec2{width, width * aspect};
        const float detail = std::min(1.0F, kMaxDetail / width);
        const int w = std::max(1, static_cast<int>(size.x * detail)), h = std::max(1, static_cast<int>(size.y * detail));

        const auto now = Clock::now();
        if (s.questArtMovie != movie) {
            s.questArtMovie = movie;
            s.questArtStart = now;
            s.questArtTexture.Release();
        }
        const auto look = theme::Look();
        // Fallout 4 and the classic styles show every movie in the HUD colour; the others leave colour art alone.
        const bool tinted = look == theme::Family::Fallout4 || look == theme::Family::NewVegas || !movie->Colored();
        const auto tick = static_cast<std::uint32_t>(std::chrono::duration<double>(now - s.questArtStart).count() * movie->Fps());
        if (!s.questArtTexture || tick != s.questArtTick || tinted != s.questArtTinted || s.questArtTexture.width != w || s.questArtTexture.height != h) {
            auto image = movie->Render(tick, w, h);
            if (tinted && movie->Colored())
                for (std::size_t i = 0; i < image.rgba.size(); i += 4) {
                    auto* p = &image.rgba[i];
                    p[0] = p[1] = p[2] = static_cast<std::uint8_t>((p[0] * 54 + p[1] * 183 + p[2] * 19) >> 8);
                }
            s.questArtTexture.Release();
            s.questArtTexture = client.UploadRgba(w, h, image.rgba.data());
            s.questArtTick = tick;
            s.questArtTinted = tinted;
        }
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float left = at.x + (width - size.x) / 2;
        if (s.questArtTexture)
            ImGui::GetWindowDrawList()->AddImage(s.questArtTexture.Id(), {left, at.y}, {left + size.x, at.y + size.y}, {0, 0}, {1, 1},
                                                 tinted ? theme::Ink() : IM_COL32_WHITE);
        ImGui::Dummy({width, size.y});
    }
}
