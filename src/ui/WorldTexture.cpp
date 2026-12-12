#ifndef FUSIONMAP_PREVIEW
#include "pch.h"
#endif
#include "ui/WorldTexture.h"

#include <d3d11.h>
#include <dxgi1_4.h>
#include <spdlog/spdlog.h>
#include <wrl/client.h>
#include <array>
#include <cstring>
#include <fstream>
#include <limits>
#include <span>
#include <thread>
#include <vector>

namespace fo76mm::ui {
    namespace {
        constexpr std::size_t kHeight = 3, kWidth = 4, kMips = 7, kFourCC = 21;
        constexpr std::uint32_t kSmallestSide = 4096;

        std::uint64_t FreeVideoMemory(ID3D11Device* device) {
            constexpr auto unknown = std::numeric_limits<std::uint64_t>::max();
            Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
            Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
            Microsoft::WRL::ComPtr<IDXGIAdapter3> budget;
            DXGI_QUERY_VIDEO_MEMORY_INFO info{};
            if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter.As(&budget)) ||
                FAILED(budget->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info)) || !info.Budget)
                return unknown;
            return info.Budget > info.CurrentUsage ? info.Budget - info.CurrentUsage : 0;
        }
    }

    std::weak_ptr<WorldTexture::Load> WorldTexture::latest_;

    // A 16K image has mips (BC7); one that does not fit in video memory loads from a smaller mip.
    void WorldTexture::Read(Load& load) {
        std::ifstream file(load.path, std::ios::binary | std::ios::ate);
        std::array<std::uint32_t, 37> header{};
        std::uint64_t left = file ? static_cast<std::uint64_t>(file.tellg()) : 0;
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(header.data()), sizeof(header))) return;
        const std::size_t headerSize = header[kFourCC] == 0x30315844 ? 148 : 128;
        std::uint64_t offset = headerSize;
        left -= headerSize;
        const auto drop = [&] {
            if (headerSize != 148 || header[kMips] < 2 || header[kWidth] / 2 < kSmallestSide) return false;
            const auto mip = static_cast<std::uint64_t>(header[kWidth]) * header[kHeight];
            offset += mip;
            left -= mip;
            header[kWidth] /= 2;
            header[kHeight] /= 2;
            --header[kMips];
            spdlog::warn("realistic map: not enough video memory, loading it at {}", header[kWidth]);
            return true;
        };
        const auto available = FreeVideoMemory(load.device);
        while (left > available && drop()) {}
        do {
            std::vector<std::byte> bytes(headerSize + left);
            std::memcpy(bytes.data(), header.data(), headerSize);
            file.clear();
            file.seekg(static_cast<std::streamoff>(offset));
            if (!file.read(reinterpret_cast<char*>(bytes.data() + headerSize), static_cast<std::streamsize>(left))) return;
            load.texture = fusionui::LoadDds(load.device, std::span<const std::byte>(bytes)).value_or(fusionui::Texture{});
        } while (!load.texture && drop());
    }

    const fusionui::Texture* WorldTexture::Get(ID3D11Device* device, const std::filesystem::path& path, const std::string& signature) {
        if (!device) return nullptr;
        const auto same = [&](const std::shared_ptr<Load>& load) {
            return load && load->path == path && load->signature == signature && load->device == device;
        };
        if (!same(load_)) {
            load_ = latest_.lock();
            if (!same(load_)) {
                load_ = std::make_shared<Load>();
                load_->path = path;
                load_->signature = signature;
                load_->device = device;
                latest_ = load_;
                device->AddRef();
                std::thread([load = load_] {
                    try {
                        Read(*load);
                    } catch (const std::exception& error) {
                        spdlog::warn("realistic map: {}", error.what());
                    }
                    load->device->Release();
                    load->done = true;
                }).detach();
            }
        }
        return load_->done && load_->texture ? &load_->texture : nullptr;
    }
}
