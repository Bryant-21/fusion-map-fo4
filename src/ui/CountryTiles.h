#pragma once

#include "fusionui/Texture.h"
#include "map/Country.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

struct ID3D11Device;

namespace fo76mm::ui {
    // The country's picture in tiles, drawn by Fusion World on worker threads and shared by every map view.
    class CountryTiles {
    public:
        // FusionWorld_Api::drawMap.
        using Source = bool (*)(double west, double north, double cellsPerPixel, std::uint32_t width, std::uint32_t height,
                                std::uint8_t* rgba, bool wait);
        // `piece` in atlas cells, and where it is in the texture.
        using Draw = std::function<void(const fusionui::Texture&, const country::Rect& piece, const country::Rect& uv)>;

        static CountryTiles& Get();
        void SetSource(Source source) { source_ = source; }
        // Render thread. Calls `draw` for what is ready of `area`; the rest follows over the next frames.
        void Visit(ID3D11Device* device, const country::Rect& area, double pixelsPerCell, const Draw& draw);
        void Release();

    private:
        using Clock = std::chrono::steady_clock;
        enum class Drawn { Nothing, Draft, Whole };  // Draft: without the roads and towns not planned yet
        struct Entry {
            fusionui::Texture texture;
            std::vector<std::uint8_t> pixels;  // waiting for its upload
            Clock::time_point wanted;
            double distance = 0;               // from the middle of the view
            Drawn drawn = Drawn::Nothing;
            bool busy = false;
        };
        void Work(bool plans);
        std::pair<const country::Tile, Entry>* Next(bool plans);
        const Entry* Ready(const country::Tile& tile) const;

        std::atomic<Source> source_ = nullptr;
        bool working_ = false;
        std::mutex mutex_;
        std::condition_variable wake_;
        std::map<country::Tile, Entry> tiles_;
        std::vector<std::pair<Clock::time_point, fusionui::Texture>> retired_;  // this frame may still draw them
    };
}
