#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fo76mm::photos::files {

struct Photo {
    std::filesystem::path path;
    std::uintmax_t size{};
    std::filesystem::file_time_type modified{};
    std::uint32_t width{};
    std::uint32_t height{};
};

inline std::wstring Lower(std::wstring value)
{
    std::ranges::transform(value, value.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return value;
}

inline std::wstring Key(const std::filesystem::path& path)
{
    std::error_code ec;
    auto canonical = std::filesystem::weakly_canonical(path, ec);
    if (ec) canonical = std::filesystem::absolute(path, ec);
    return Lower((ec ? path : canonical).lexically_normal().native());
}

inline std::filesystem::path SteamScreenshotsPath(const std::filesystem::path& steamRoot, std::uint32_t activeUser)
{
    if (steamRoot.empty() || !activeUser) return {};
    return steamRoot / L"userdata" / std::to_wstring(activeUser) / L"760" / L"remote" / L"377160" / L"screenshots";
}

inline bool IsWithin(const std::filesystem::path& path, const std::filesystem::path& root)
{
    std::error_code ec;
    const auto canonicalPath = std::filesystem::weakly_canonical(path, ec);
    if (ec) return false;
    const auto canonicalRoot = std::filesystem::weakly_canonical(root, ec);
    if (ec) return false;
    const auto relative = canonicalPath.lexically_relative(canonicalRoot);
    const auto native = relative.native();
    return !relative.empty() && native != L".." && !native.starts_with(L"..\\") && !native.starts_with(L"../");
}

inline bool ReadPngDimensions(const std::filesystem::path& path, std::uint32_t& width, std::uint32_t& height)
{
    std::array<unsigned char, 24> header{};
    std::ifstream stream(path, std::ios::binary);
    if (!stream.read(reinterpret_cast<char*>(header.data()), header.size())) return false;
    constexpr std::array<unsigned char, 8> signature{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (!std::equal(signature.begin(), signature.end(), header.begin()) ||
        std::string_view(reinterpret_cast<const char*>(header.data() + 12), 4) != "IHDR") return false;
    const auto read32 = [&](std::size_t offset) {
        return (static_cast<std::uint32_t>(header[offset]) << 24) |
               (static_cast<std::uint32_t>(header[offset + 1]) << 16) |
               (static_cast<std::uint32_t>(header[offset + 2]) << 8) |
               static_cast<std::uint32_t>(header[offset + 3]);
    };
    width = read32(16);
    height = read32(20);
    if (!width || !height || width > 32768 || height > 32768) return false;
    constexpr std::array<unsigned char, 12> endChunk{0, 0, 0, 0, 'I', 'E', 'N', 'D', 0xAE, 0x42, 0x60, 0x82};
    std::array<unsigned char, 12> tail{};
    stream.clear();
    stream.seekg(-static_cast<std::streamoff>(tail.size()), std::ios::end);
    return stream.read(reinterpret_cast<char*>(tail.data()), tail.size()) && tail == endChunk;
}

inline bool ReadJpegDimensions(const std::filesystem::path& path, std::uint32_t& width, std::uint32_t& height)
{
    std::ifstream stream(path, std::ios::binary);
    unsigned char start[2]{};
    if (!stream.read(reinterpret_cast<char*>(start), 2) || start[0] != 0xFF || start[1] != 0xD8) return false;
    stream.seekg(-2, std::ios::end);
    unsigned char end[2]{};
    if (!stream.read(reinterpret_cast<char*>(end), 2) || end[0] != 0xFF || end[1] != 0xD9) return false;
    stream.clear();
    stream.seekg(2, std::ios::beg);
    while (stream) {
        unsigned char markerStart{};
        if (!stream.read(reinterpret_cast<char*>(&markerStart), 1)) break;
        if (markerStart != 0xFF) continue;
        unsigned char marker{};
        do {
            if (!stream.read(reinterpret_cast<char*>(&marker), 1)) return false;
        } while (marker == 0xFF);
        if (marker == 0xD9) break;
        if (marker == 0x00 || marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) continue;
        unsigned char lengthBytes[2]{};
        if (!stream.read(reinterpret_cast<char*>(lengthBytes), 2)) return false;
        const auto length = static_cast<std::uint16_t>((lengthBytes[0] << 8) | lengthBytes[1]);
        if (length < 2) return false;
        const bool frame = (marker >= 0xC0 && marker <= 0xC3) || (marker >= 0xC5 && marker <= 0xC7) ||
            (marker >= 0xC9 && marker <= 0xCB) || (marker >= 0xCD && marker <= 0xCF);
        if (frame) {
            unsigned char dimensions[5]{};
            if (length < 7 || !stream.read(reinterpret_cast<char*>(dimensions), 5)) return false;
            height = static_cast<std::uint32_t>((dimensions[1] << 8) | dimensions[2]);
            width = static_cast<std::uint32_t>((dimensions[3] << 8) | dimensions[4]);
            return width && height && width <= 32768 && height <= 32768;
        }
        stream.seekg(static_cast<std::streamoff>(length - 2), std::ios::cur);
    }
    return false;
}

inline std::vector<Photo> ScanImages(const std::filesystem::path& directory, std::wstring_view prefixValue, bool jpeg)
{
    std::vector<Photo> result;
    std::error_code ec;
    std::filesystem::directory_iterator entries(directory,
        std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) return result;
    const auto prefix = Lower(std::wstring{prefixValue});
    for (const auto& entry : entries) {
        if (!entry.is_regular_file(ec) || ec) { ec.clear(); continue; }
        const auto& path = entry.path();
        const auto name = Lower(path.filename().native());
        const auto extension = Lower(path.extension().native());
        const bool png = extension == L".png";
        const bool jpg = jpeg && (extension == L".jpg" || extension == L".jpeg");
        if ((!png && !jpg) || (!prefix.empty() && !name.starts_with(prefix)) || !IsWithin(path, directory)) continue;
        Photo photo;
        photo.path = path;
        photo.size = entry.file_size(ec);
        if (ec || !photo.size) { ec.clear(); continue; }
        photo.modified = entry.last_write_time(ec);
        const bool valid = !ec && (png ? ReadPngDimensions(path, photo.width, photo.height) :
            ReadJpegDimensions(path, photo.width, photo.height));
        if (!valid) { ec.clear(); continue; }
        result.push_back(std::move(photo));
    }
    std::ranges::sort(result, [](const Photo& left, const Photo& right) {
        if (left.modified != right.modified) return left.modified > right.modified;
        return left.path.filename().native() > right.path.filename().native();
    });
    return result;
}

inline std::vector<Photo> Scan(const std::filesystem::path& directory, std::wstring_view prefixValue)
{
    return ScanImages(directory, prefixValue, false);
}

inline std::vector<Photo> ScanSteam(const std::filesystem::path& directory)
{
    return ScanImages(directory, {}, true);
}

}
