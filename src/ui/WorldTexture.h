#pragma once

#include "fusionui/Texture.h"

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

namespace fo76mm::ui {
    // The Realistic style's whole-world image, read and uploaded off the render thread. Clients drawing the same image share it.
    class WorldTexture {
    public:
        // Null while it loads (Loading) and when it could not be read.
        const fusionui::Texture* Get(ID3D11Device* device, const std::filesystem::path& path, const std::string& signature);
        bool Loading() const { return load_ && !load_->done; }
        void Release() { load_.reset(); }

    private:
        struct Load {
            std::filesystem::path path;
            std::string signature;
            ID3D11Device* device{};
            fusionui::Texture texture;  // the loader's until `done`
            std::atomic<bool> done = false;
            ~Load() { texture.Release(); }
        };
        static void Read(Load& load);
        static std::weak_ptr<Load> latest_;
        std::shared_ptr<Load> load_;
    };
}
