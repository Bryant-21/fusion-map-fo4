#include "map/RealisticMap.h"
#include "fusionframework/Config.h"
#include "ui/UiText.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <format>
#include <fstream>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <spdlog/spdlog.h>

namespace fo76mm::realistic {
    namespace {
        constexpr int kSmallestSide = 4096, kDefaultSide = 8192, kLargestSide = 16384;
        // Above kDefaultSide the renderer writes BC7 with mips down to one 4x4 block (crates/fsm_world_render/src/mips.rs).
        constexpr std::uint32_t MipCount(int side) { return static_cast<std::uint32_t>(std::bit_width(static_cast<unsigned>(side)) - 2); }
        constexpr std::uint64_t FileSize(int side) {
            if (side <= kDefaultSide) return 128ULL + static_cast<std::uint64_t>(side) * side * 4;
            std::uint64_t size = 148;
            for (std::uint64_t mip = side; mip >= 4; mip /= 2) size += mip * mip;
            return size;
        }
        using Clock = std::chrono::steady_clock;
        // Mirrors FsmWorldRenderRequest in crates/fsm_world_render/src/lib.rs.
        struct RenderRequest {
            const char* const* plugins;
            std::uint32_t pluginCount;
            const char* dataDir;
            const char* worldPlugin;
            std::uint32_t worldObject;
            double left, top, right, bottom;
            std::uint32_t side, threads;
            const char* output;
            const std::atomic<int>* cancel;
            std::atomic<int>* progress;
        };
        using RenderFunction = int (*)(const RenderRequest*, char*, std::size_t);
        struct Fingerprint {
            std::uint64_t value = 14695981039346656037ull;
            void Add(std::string_view text) {
                for (const auto c : text) { value ^= static_cast<unsigned char>(c); value *= 1099511628211ull; }
                value ^= 255; value *= 1099511628211ull;
            }
            void File(const std::filesystem::path& path) {
                // UTF-8: generic_string() throws on a mod file whose name the ANSI code page cannot hold.
                const auto name = path.generic_u8string();
                Add(std::string_view(reinterpret_cast<const char*>(name.data()), name.size()));
                Add(std::to_string(std::filesystem::file_size(path)));
                Add(std::to_string(std::filesystem::last_write_time(path).time_since_epoch().count()));
            }
            std::string Hex() const { return std::format("{:016x}", value); }
        };
        std::string RequestKey(const topo::Request& r) {
            Fingerprint hash;
            hash.Add(r.plugin); hash.Add(std::to_string(r.object));
            hash.Add(std::format("{},{},{},{}", r.bounds.left, r.bounds.top, r.bounds.right, r.bounds.bottom));
            return topo::CacheKey(r.world) + "-" + hash.Hex();
        }
        bool ValidImage(const std::filesystem::path& path, int side) {
            std::ifstream file(path, std::ios::binary);
            std::array<std::uint32_t, 37> header{};
            if (!file.read(reinterpret_cast<char*>(header.data()), sizeof(header))) return false;
            std::error_code error;
            const auto pixels = static_cast<std::uint32_t>(side);
            if (header[0] != 0x20534444 || header[1] != 124 || header[3] != pixels || header[4] != pixels || header[19] != 32 ||
                std::filesystem::file_size(path, error) != FileSize(side) || error) return false;
            if (side > kDefaultSide)
                return header[7] == MipCount(side) && header[20] == 4 && header[21] == 0x30315844 && header[32] == 98;
            return header[7] <= 1 && (header[20] & 0x44) == 0x40 && header[21] == 0 && header[22] == 32;
        }
        // The largest size renders inside the game, so it also needs free memory.
        bool Fits(const std::filesystem::path& folder, int side) {
            constexpr std::uint64_t kMargin = 256ULL << 20, kRenderMemory = 2ULL << 30;
            std::error_code error;
            const auto disk = std::filesystem::space(folder, error);
            if (!error && disk.available < FileSize(side) + kMargin) return false;
            MEMORYSTATUSEX memory{.dwLength = sizeof(memory)};
            return side < kLargestSide || !GlobalMemoryStatusEx(&memory) || memory.ullAvailPageFile >= kRenderMemory;
        }
        topo::Bounds Frame(const topo::Bounds& b) {
            const double span = std::max(b.right - b.left, b.top - b.bottom);
            const double x = (b.left + b.right) / 2, y = (b.top + b.bottom) / 2;
            return {x - span / 2, y + span / 2, x + span / 2, y - span / 2};
        }
        class Runtime {
        public:
            Runtime() : worker_([this](std::stop_token stop) { Work(stop); }) {
                // Keep the logger alive until the background worker has joined during static teardown.
                (void)spdlog::default_logger();
            }
            ~Runtime() { cancel_.request_stop(); worker_.request_stop(); wake_.notify_all(); }
            void Configure(std::vector<std::filesystem::path> plugins, std::filesystem::path data,
                           std::filesystem::path cache, std::filesystem::path renderer) {
                std::scoped_lock lock(mutex_);
                cancel_.request_stop(); cancel_ = std::stop_source{};
                ++generation_;
                plugins_ = std::move(plugins); data_ = std::move(data); cache_ = std::move(cache); renderer_ = std::move(renderer);
                entries_.clear(); pending_.clear();
            }
            std::shared_ptr<const Image> Request(const topo::Request& request) {
                std::scoped_lock lock(mutex_);
                last_ = request;
                return Find(request);
            }
            void SetSide(int side) {
                std::scoped_lock lock(mutex_);
                const bool changed = std::exchange(sideSet_, true) && side != side_;
                side_ = side;
                if (!changed) return;
                cancel_.request_stop(); cancel_ = std::stop_source{};
                ++generation_;
                entries_.clear(); pending_.clear();
                purge_ = true;
                if (last_) Find(*last_);
                wake_.notify_one();
            }
            // Cancels every render in flight; the other worlds' entries re-request and reuse their caches.
            void Rebake(const topo::Request& request) {
                std::scoped_lock lock(mutex_);
                cancel_.request_stop(); cancel_ = std::stop_source{};
                ++generation_;
                entries_.clear(); pending_.clear();
                if (cache_.empty() || topo::CacheKey(request.world).empty()) return;
                const auto folder = cache_ / RequestKey(request);
                std::error_code ignored;
                std::filesystem::remove(folder / "inputs.txt", ignored);
                std::filesystem::remove(folder / "map.dds", ignored);
                spdlog::info("realistic map: cleared {} for a rebake", request.world);
            }
        private:
            struct Entry { topo::Request request; std::shared_ptr<const Image> image; };
            std::shared_ptr<const Image> Find(const topo::Request& request) {
                for (const auto& entry : entries_) if (entry.request == request) return entry.image;
                auto image = std::make_shared<Image>();
                image->status = i18n::Text("Checking whole-world render cache...");
                if (plugins_.empty() || !request.bounds.Valid() || request.plugin.empty() || topo::CacheKey(request.world).empty())
                    image->status = i18n::Text("Worldspace render inputs are unavailable.");
                else {
                    pending_.push_back(entries_.size());
                    wake_.notify_one();
                }
                entries_.push_back({request, image});
                return image;
            }
            static void Purge(const std::filesystem::path& cache) {
                std::error_code error;
                for (std::filesystem::directory_iterator world(cache, error), end; !error && world != end; world.increment(error)) {
                    std::error_code ignored;
                    std::filesystem::remove(world->path() / "inputs.txt", ignored);
                    std::filesystem::remove(world->path() / "map.dds", ignored);
                }
                spdlog::info("realistic map: cleared the cached images for a new render size");
            }
            void Publish(std::size_t entry, std::uint64_t generation, Image image) {
                std::scoped_lock lock(mutex_);
                if (generation == generation_) entries_[entry].image = std::make_shared<Image>(std::move(image));
            }
            void Render(const std::filesystem::path& renderer, const std::vector<std::filesystem::path>& plugins,
                        const std::filesystem::path& data, const std::filesystem::path& output, const topo::Request& request,
                        const topo::Bounds& frame, int side, std::stop_token stop, std::size_t entry, std::uint64_t generation) {
                const auto library = LoadLibraryW(renderer.c_str());
                if (!library) throw std::runtime_error(std::format("Cannot load the world renderer (Windows error {})", GetLastError()));
                const auto unload = std::unique_ptr<std::remove_pointer_t<HMODULE>, decltype(&FreeLibrary)>(library, &FreeLibrary);
                const auto render = reinterpret_cast<RenderFunction>(GetProcAddress(library, "fsm_world_render"));
                if (!render) throw std::runtime_error("World renderer has no fsm_world_render entry point");
                std::vector<std::string> paths;
                for (const auto& plugin : plugins) paths.push_back(reinterpret_cast<const char*>(plugin.u8string().c_str()));
                std::vector<const char*> pointers;
                for (const auto& path : paths) pointers.push_back(path.c_str());
                const auto dataText = std::string(reinterpret_cast<const char*>(data.u8string().c_str()));
                const auto outputText = std::string(reinterpret_cast<const char*>(output.u8string().c_str()));
                std::atomic<int> cancel = 0, progress = 0;
                const RenderRequest call{pointers.data(), static_cast<std::uint32_t>(pointers.size()), dataText.c_str(),
                    request.plugin.c_str(), request.object, frame.left, frame.top, frame.right, frame.bottom,
                    static_cast<std::uint32_t>(side), 2, outputText.c_str(), &cancel, &progress};
                std::array<char, 1024> message{};
                std::atomic<int> code = -1;
                std::thread worker([&] {
                    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                    code = render(&call, message.data(), message.size());
                });
                while (code == -1) {
                    if (stop.stop_requested()) cancel = 1;
                    Publish(entry, generation, {{}, {}, i18n::Format("Rendering terrain: {}%.", progress.load())});
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                }
                worker.join();
                if (stop.stop_requested()) throw std::runtime_error("World render cancelled");
                if (code != 0) throw std::runtime_error(std::format("World renderer failed: {}", message.data()));
                if (!ValidImage(output, side)) throw std::runtime_error("World renderer produced an incomplete image");
                spdlog::info("realistic map: rendered {}", message.data());
            }
            void Work(std::stop_token stop) {
                SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
                while (!stop.stop_requested()) {
                    std::unique_lock lock(mutex_);
                    if (!wake_.wait(lock, stop, [this] { return purge_ || !pending_.empty(); })) return;
                    if (std::exchange(purge_, false)) {
                        const auto cache = cache_;
                        lock.unlock();
                        Purge(cache);
                        continue;
                    }
                    const auto entry = pending_.front(); pending_.pop_front();
                    const auto request = entries_[entry].request;
                    const auto generation = generation_;
                    const auto chosen = side_;
                    const auto plugins = plugins_;
                    const auto data = data_, cache = cache_, renderer = renderer_;
                    const auto cancel = cancel_.get_token();
                    lock.unlock();
                    const auto folder = cache / RequestKey(request);
                    const auto part = folder / "map.part.dds", image = folder / "map.dds";
                    try {
                        if (!std::filesystem::is_regular_file(renderer)) throw std::runtime_error("Whole-world renderer is missing from the mod installation");
                        std::vector<std::filesystem::path> assets;
                        for (const auto& file : std::filesystem::directory_iterator(data))
                            if (file.is_regular_file() && _wcsicmp(file.path().extension().c_str(), L".ba2") == 0) assets.push_back(file.path());
                        for (const auto* type : {"meshes", "materials", "textures"}) {
                            const auto root = data / type;
                            if (!std::filesystem::is_directory(root)) continue;
                            for (const auto& file : std::filesystem::recursive_directory_iterator(root)) {
                                if (cancel.stop_requested()) throw std::runtime_error("World render cancelled");
                                if (file.is_regular_file()) assets.push_back(file.path());
                            }
                        }
                        std::ranges::sort(assets);
                        // shortcut: size/mtime invalidation; remove the cache after tools preserve both while replacing assets.
                        const auto sign = [&](int side) {
                            Fingerprint fingerprint;
                            fingerprint.Add(std::format("b21-realistic-v6-terrain-lod-objects-{}", side)); fingerprint.Add(RequestKey(request));
                            fingerprint.File(renderer);
                            for (const auto& plugin : plugins) fingerprint.File(plugin);
                            for (const auto& asset : assets) fingerprint.File(asset);
                            return fingerprint.Hex();
                        };
                        std::string previous;
                        std::ifstream(folder / "inputs.txt") >> previous;
                        const auto frame = Frame(request.bounds);
                        std::filesystem::create_directories(folder);
                        // 16K of a world under eight cells wide would be finer than the landscape's own textures.
                        int side = frame.right - frame.left < 8 * 4096.0 ? std::min(chosen, kDefaultSide) : chosen;
                        std::string signature;
                        bool cached = false;
                        for (;; side /= 2) {
                            signature = sign(side);
                            cached = previous == signature && ValidImage(image, side);
                            if (cached || side <= kSmallestSide || Fits(folder, side)) break;
                            spdlog::warn("realistic map {}: no room for a {} render", request.world, side);
                        }
                        if (!cached) {
                            std::filesystem::remove(part);
                            Publish(entry, generation, {{}, {}, i18n::Text("Starting background terrain render...")});
                            Render(renderer, plugins, data, part, request, frame, side, cancel, entry, generation);
                            if (cancel.stop_requested()) throw std::runtime_error("World render cancelled");
                            if (!MoveFileExW(part.c_str(), image.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
                                throw std::runtime_error("Cannot publish completed world render");
                            std::ofstream stamp(folder / "inputs.txt", std::ios::trunc);
                            stamp << signature << '\n';
                            stamp.flush();
                            if (!stamp) throw std::runtime_error("Cannot save world-render cache signature");
                            spdlog::info("realistic map: cached {} at {}", request.world, fusionframework::config::Utf8(image));
                        } else spdlog::info("realistic map: using complete world cache for {} at {}", request.world, fusionframework::config::Utf8(image));
                        Publish(entry, generation, {image, frame, {}, std::format("{}-{}", signature, generation)});
                    } catch (const std::exception& error) {
                        if (!cancel.stop_requested()) {
                            spdlog::warn("realistic map {}: {}", request.world, error.what());
                            Publish(entry, generation, {{}, {}, i18n::Format("Realistic map unavailable: {}", error.what())});
                        }
                    }
                    std::error_code ignored;
                    std::filesystem::remove(part, ignored);
                }
            }
            std::mutex mutex_;
            std::condition_variable_any wake_;
            std::stop_source cancel_;
            std::uint64_t generation_ = 0;
            int side_ = kDefaultSide;
            bool sideSet_ = false, purge_ = false;
            std::optional<topo::Request> last_;
            std::vector<std::filesystem::path> plugins_;
            std::filesystem::path data_, cache_, renderer_;
            std::vector<Entry> entries_;
            std::deque<std::size_t> pending_;
            std::jthread worker_;
        };
        Runtime& Instance() { static Runtime runtime; return runtime; }
    }
    void Configure(std::vector<std::filesystem::path> plugins, std::filesystem::path data,
                   std::filesystem::path cache, std::filesystem::path renderer) {
        Instance().Configure(std::move(plugins), std::move(data), std::move(cache), std::move(renderer));
    }
    std::shared_ptr<const Image> RequestWorld(const topo::Request& request) { return Instance().Request(request); }
    void Rebake(const topo::Request& request) { Instance().Rebake(request); }
    void SetSide(int side) { Instance().SetSide(side); }
}
