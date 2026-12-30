#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/CountryTiles.h"

#include <d3d11.h>
#include <Windows.h>
#include <algorithm>
#include <cmath>
#include <iterator>
#include <thread>

namespace fo76mm::ui {
    namespace {
        // Drawn past the tile's edges, so filtering finds the neighbour's pixels there.
        constexpr int kBorder = 1, kSide = country::kTilePixels + 2 * kBorder;
        constexpr int kWorkers = 4, kUploads = 3;
        constexpr std::size_t kKept = 256;  // 67 MB of video memory
        constexpr auto kStale = std::chrono::milliseconds(500);
    }

    CountryTiles& CountryTiles::Get() {
        // Leaked: its workers outlive this DLL's statics.
        static auto* tiles = new CountryTiles;
        return *tiles;
    }

    std::pair<const country::Tile, CountryTiles::Entry>* CountryTiles::Next(bool plans) {
        std::pair<const country::Tile, Entry>* next = nullptr;
        const auto now = Clock::now();
        for (auto& item : tiles_) {
            const auto& entry = item.second;
            if (entry.busy || entry.drawn == Drawn::Whole || (!plans && entry.drawn == Drawn::Draft) || now - entry.wanted > kStale) continue;
            if (!next || std::pair(entry.drawn, entry.distance) < std::pair(next->second.drawn, next->second.distance)) next = &item;
        }
        return next;
    }

    void CountryTiles::Work(bool plans) {
        ::SetThreadPriority(::GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        std::unique_lock lock(mutex_);
        while (true) {
            auto* item = Next(plans);
            if (!item) {
                wake_.wait(lock);
                continue;
            }
            auto& [tile, entry] = *item;  // a busy entry is never erased
            entry.busy = true;
            const bool wait = entry.drawn == Drawn::Draft;
            lock.unlock();
            const auto bounds = country::Bounds(tile);
            const double cells = country::TileCells(tile.level) / country::kTilePixels;
            std::vector<std::uint8_t> pixels(std::size_t{kSide} * kSide * 4);
            const bool whole = source_.load()(bounds.left - kBorder * cells, -(bounds.top - kBorder * cells), cells, kSide, kSide, pixels.data(), wait);
            lock.lock();
            entry.pixels = std::move(pixels);
            entry.drawn = whole || wait ? Drawn::Whole : Drawn::Draft;
            entry.busy = false;
        }
    }

    const CountryTiles::Entry* CountryTiles::Ready(const country::Tile& tile) const {
        const auto it = tiles_.find(tile);
        return it != tiles_.end() && it->second.texture ? &it->second : nullptr;
    }

    void CountryTiles::Visit(ID3D11Device* device, const country::Rect& area, double pixelsPerCell, const Draw& draw) {
        if (!source_ || !device) return;
        const auto now = Clock::now();
        const int level = country::LevelFor(pixelsPerCell);
        const double side = country::TileCells(level);
        const double cx = (area.left + area.right) / 2, cy = (area.top + area.bottom) / 2;
        const auto wanted = country::Covering(area, level);

        std::unique_lock lock(mutex_);
        std::erase_if(retired_, [&](auto& old) {
            if (now - old.first < kStale) return false;
            old.second.Release();
            return true;
        });
        int uploads = 0;
        bool pending = false;
        for (const auto& tile : wanted) {
            auto& entry = tiles_[tile];
            entry.wanted = now;
            entry.distance = std::hypot((tile.x + 0.5) * side - cx, (tile.y + 0.5) * side - cy);
            pending |= entry.drawn != Drawn::Whole;
            if (entry.pixels.empty() || uploads == kUploads) continue;
            ++uploads;
            if (entry.texture) retired_.emplace_back(now, entry.texture);
            entry.texture = fusionui::CreateRgbaTexture(device, kSide, kSide, entry.pixels.data()).value_or(fusionui::Texture{});
            entry.pixels = {};
        }

        const auto show = [&](const country::Tile& tile, const Entry& entry, const country::Rect& piece) {
            const auto bounds = country::Bounds(tile);
            const double cells = country::TileCells(tile.level) / country::kTilePixels;
            draw(entry.texture, piece,
                 {((piece.left - bounds.left) / cells + kBorder) / kSide, ((piece.top - bounds.top) / cells + kBorder) / kSide,
                  ((piece.right - bounds.left) / cells + kBorder) / kSide, ((piece.bottom - bounds.top) / cells + kBorder) / kSide});
        };
        for (const auto& tile : wanted) {
            const auto bounds = country::Bounds(tile);
            if (const auto* entry = Ready(tile)) {
                show(tile, *entry, bounds);
                continue;
            }
            // Until it is drawn, a coarser tile's part or the finer ones left from before.
            bool covered = false;
            for (auto parent = tile; !covered && parent.level > country::kFirstLevel;) {
                parent = parent.Parent();
                const auto* entry = Ready(parent);
                if (!entry) continue;
                tiles_[parent].wanted = now;
                show(parent, *entry, bounds);
                covered = true;
            }
            for (int i = 0; !covered && i < 4; ++i) {
                const country::Tile child{tile.level + 1, tile.x * 2 + i % 2, tile.y * 2 + i / 2};
                if (const auto* entry = Ready(child)) {
                    tiles_[child].wanted = now;
                    show(child, *entry, country::Bounds(child));
                }
            }
        }

        while (tiles_.size() > kKept) {
            auto oldest = tiles_.end();
            for (auto it = tiles_.begin(); it != tiles_.end(); ++it)
                if (!it->second.busy && now - it->second.wanted > kStale && (oldest == tiles_.end() || it->second.wanted < oldest->second.wanted)) oldest = it;
            if (oldest == tiles_.end()) break;
            oldest->second.texture.Release();
            tiles_.erase(oldest);
        }
        if (!pending) return;
        // Planning takes up to a second, so one worker only draws what new views show first.
        if (!std::exchange(working_, true))
            for (int i = 0; i < kWorkers; ++i) std::thread([this, i] { Work(i > 0); }).detach();
        lock.unlock();
        wake_.notify_all();
    }

    void CountryTiles::Release() {
        std::scoped_lock lock(mutex_);
        for (auto& [_, texture] : retired_) texture.Release();
        retired_.clear();
        for (auto it = tiles_.begin(); it != tiles_.end();) {
            it->second.texture.Release();
            it->second.drawn = Drawn::Nothing;
            it = it->second.busy ? std::next(it) : tiles_.erase(it);
        }
    }
}
