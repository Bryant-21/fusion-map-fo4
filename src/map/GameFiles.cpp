#include "pch.h"
#include "map/GameFiles.h"
#include "map/Ba2.h"

#include "fusionframework/TextureArchive.h"

#include <RE/T/TESDataHandler.h>

namespace fo76mm::gamefiles {
    namespace {
        std::string Lower(std::string s) {
            std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        }

        // UTF-8: path::string() throws on a file name the ANSI code page cannot hold.
        std::string Lower(const std::filesystem::path& path) {
            const auto text = path.u8string();
            return Lower(std::string(reinterpret_cast<const char*>(text.data()), text.size()));
        }

        // Data\*.ba2, lowest precedence first: "<Plugin> - Textures2.ba2" belongs to <Plugin>, so a later
        // plugin's archive overrides an earlier one, as the engine resolves them.
        std::vector<std::filesystem::path> ArchivesInLoadOrder() {
            std::vector<std::string> plugins;
            if (auto* data = RE::TESDataHandler::GetSingleton())
                for (auto* file : data->files)
                    if (file) plugins.emplace_back(file->GetFilename());
            std::vector<std::filesystem::path> archives;
            std::error_code ec;
            for (const auto& item : std::filesystem::directory_iterator("Data", ec))
                if (Lower(item.path().extension()) == ".ba2") archives.push_back(item.path());
            return fusionframework::archives::OrderTextureArchives(archives, plugins);
        }

        std::vector<std::byte> ReadLoose(const std::string& path, std::size_t maxBytes) {
            // A plain string: filesystem::path throws on a record's letters that are none in the system code page.
            std::ifstream in("Data\\" + path, std::ios::binary | std::ios::ate);
            if (!in) return {};
            std::vector<std::byte> bytes((std::min)(static_cast<std::size_t>(in.tellg()), maxBytes));
            in.seekg(0);
            in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
            return in ? bytes : std::vector<std::byte>{};
        }
    }

    std::vector<std::byte> Read(const std::string& path, std::size_t maxBytes) {
        // Not BSResourceNiBinaryStream: it opens archived textures but its background read can
        // outlive the stream and write into freed memory (CTD in BSSystemFileStreamer::RequestAt).
        if (auto bytes = ReadLoose(path, maxBytes); !bytes.empty()) return bytes;
        return ReadArchived(path, maxBytes);
    }

    std::vector<std::byte> ReadArchived(const std::string& path, std::size_t maxBytes) {
        static const auto index = [] {
            fusionframework::archives::TextureArchiveIndex built;
            built.Build(ArchivesInLoadOrder());
            return built;
        }();
        auto bytes = index.ReadDds(path).value_or(std::vector<std::byte>{});
        if (bytes.size() > maxBytes) bytes.resize(maxBytes);
        return bytes;
    }

    bool HasTerrainLod(const std::string& world) {
        const auto dir = "Meshes\\Terrain\\" + world;
        std::error_code ec;
        for (const auto& item : std::filesystem::directory_iterator(std::filesystem::path("Data") / dir, ec))
            if (Lower(item.path().extension()) == ".btr") return true;
        static const auto archived = [] {
            std::unordered_set<std::uint32_t> directories;
            const auto btr = ba2::HashPath("x.btr").extension;
            for (const auto& archive : ArchivesInLoadOrder()) ba2::CollectDirectories(archive, btr, directories);
            return directories;
        }();
        return archived.contains(ba2::HashPath(dir + "\\x.btr").directory);
    }
}
