#include "map/Ba2.h"

#include <array>
#include <cctype>
#include <cstring>
#include <fstream>
#include <string>

namespace fo76mm::ba2 {
    namespace {
        constexpr std::array<std::uint32_t, 256> kCrcTable = [] {
            std::array<std::uint32_t, 256> table{};
            for (std::uint32_t i = 0; i < 256; ++i) {
                std::uint32_t c = i;
                for (int k = 0; k < 8; ++k) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                table[i] = c;
            }
            return table;
        }();

        std::uint32_t Crc(std::string_view bytes) {
            std::uint32_t crc = 0;
            for (const unsigned char b : bytes) crc = (crc >> 8) ^ kCrcTable[(crc ^ b) & 0xFF];
            return crc;
        }

        template <class T>
        T Get(const std::byte* at) {
            T v{};
            std::memcpy(&v, at, sizeof(T));
            return v;
        }
    }

    PathHash HashPath(std::string_view path) {
        std::string p;
        for (const char c : path) p += c == '/' ? '\\' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        p.erase(0, p.find_first_not_of('\\'));
        const auto slash = p.rfind('\\');
        const auto dot = p.rfind('.');
        const auto stemBegin = slash == std::string::npos ? 0 : slash + 1;
        const bool hasExt = dot != std::string::npos && dot >= stemBegin;
        PathHash hash;
        hash.directory = Crc(slash == std::string::npos ? std::string_view{} : std::string_view(p).substr(0, slash));
        hash.file = Crc(std::string_view(p).substr(stemBegin, (hasExt ? dot : p.size()) - stemBegin));
        if (hasExt) {
            const auto ext = std::string_view(p).substr(dot + 1, 4);
            for (std::size_t i = 0; i < ext.size(); ++i)
                hash.extension |= static_cast<std::uint32_t>(static_cast<unsigned char>(ext[i])) << (i * 8);
        }
        return hash;
    }

    void CollectDirectories(const std::filesystem::path& archive, std::uint32_t extension,
                            std::unordered_set<std::uint32_t>& directories) {
        constexpr std::size_t kEntrySize = 36;
        std::ifstream in(archive, std::ios::binary);
        std::array<std::byte, 24> header{};
        if (!in.read(reinterpret_cast<char*>(header.data()), header.size())) return;
        const auto version = Get<std::uint32_t>(header.data() + 4);
        if (Get<std::uint32_t>(header.data()) != 0x58445442 || Get<std::uint32_t>(header.data() + 8) != 0x4C524E47 ||
            (version != 1 && version != 7 && version != 8))
            return;
        const auto bytes = static_cast<std::uint64_t>(Get<std::uint32_t>(header.data() + 12)) * kEntrySize;
        std::error_code ec;
        if (bytes > std::filesystem::file_size(archive, ec) || ec) return;
        std::vector<std::byte> entries(bytes);
        if (!in.read(reinterpret_cast<char*>(entries.data()), static_cast<std::streamsize>(entries.size()))) return;
        for (std::size_t at = 0; at < entries.size(); at += kEntrySize)
            if (Get<std::uint32_t>(entries.data() + at + 4) == extension)
                directories.insert(Get<std::uint32_t>(entries.data() + at + 8));
    }
}
