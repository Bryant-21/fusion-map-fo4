#include "map/TerrainRuntime.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <spdlog/spdlog.h>

namespace fo76mm::topo {
    namespace {
        class Runtime {
        public:
            Runtime() : worker_([this](std::stop_token stop) { Work(stop); }) {}
            ~Runtime() {
                {
                    std::scoped_lock lock(mutex_);
                    cancel_.request_stop();
                    worker_.request_stop();
                }
                wake_.notify_all();
            }
            void Configure(std::vector<std::filesystem::path> plugins) {
                std::scoped_lock lock(mutex_);
                cancel_.request_stop();
                plugins_ = std::move(plugins);
                current_.reset();
                cached_.clear();
                pending_ = false;
            }
            bool Configured() { std::scoped_lock lock(mutex_); return !plugins_.empty(); }
            std::shared_ptr<const Raster> RequestData(const Request& request) {
                std::scoped_lock lock(mutex_);
                for (auto it = cached_.begin(); it != cached_.end(); ++it) if (it->first == request) {
                    auto cached = *it;
                    cached_.erase(it);
                    cached_.push_front(cached);
                    return cached.second;
                }
                // The picker asks for several regions each frame. A thumbnail must never cancel an in-flight read.
                if (request.overview && current_) return nullptr;
                if (!current_ || !(*current_ == request)) {
                    cancel_.request_stop();
                    cancel_ = std::stop_source{};
                    current_ = request;
                    pending_ = true;
                    progress = 0;
                    wake_.notify_one();
                }
                return nullptr;
            }
            std::atomic<int> progress = 0;
        private:
            void Work(std::stop_token stop) {
                while (!stop.stop_requested()) {
                    std::unique_lock lock(mutex_);
                    if (!wake_.wait(lock, stop, [this] { return pending_; })) return;
                    const auto request = *current_;
                    const auto plugins = plugins_;
                    const auto cancel = cancel_.get_token();
                    pending_ = false;
                    lock.unlock();
                    auto raster = std::make_shared<Raster>(ReadTerrain(plugins, request, cancel, &progress));
                    lock.lock();
                    if (cancel.stop_requested()) continue;
                    if (raster->error.empty())
                        spdlog::info("map terrain {}: {} tiles, {}x{}, spacing {}, {} bytes in memory, cell bounds [{},{}) to [{},{})", request.world,
                            raster->tiles, raster->terrain.width, raster->terrain.height, raster->terrain.step, raster->rgba.size(),
                            raster->terrain.bounds.left / 4096, raster->terrain.bounds.right / 4096,
                            raster->terrain.bounds.bottom / 4096, raster->terrain.bounds.top / 4096);
                    else spdlog::warn("map terrain {}: {}", request.world, raster->error);
                    for (const auto& plugin : raster->skipped) spdlog::warn("map terrain {}: left out unreadable plugin {}", request.world, plugin);
                    current_.reset();
                    cached_.emplace_front(request, std::move(raster));
                    while (cached_.size() > 2) cached_.pop_back();
                }
            }
            std::mutex mutex_;
            std::condition_variable_any wake_;
            std::vector<std::filesystem::path> plugins_;
            std::optional<Request> current_;
            bool pending_ = false;
            std::stop_source cancel_;
            std::deque<std::pair<Request, std::shared_ptr<const Raster>>> cached_;
            std::jthread worker_;
        };
        Runtime& Instance() { static Runtime instance; return instance; }
    }
    void ConfigureRuntime(std::vector<std::filesystem::path> plugins) { Instance().Configure(std::move(plugins)); }
    bool RuntimeConfigured() { return Instance().Configured(); }
    std::shared_ptr<const Raster> RequestTerrain(const Request& request) { return Instance().RequestData(request); }
    int TerrainProgress() { return Instance().progress; }
}
