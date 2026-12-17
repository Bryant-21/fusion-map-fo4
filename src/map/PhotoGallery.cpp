#include "pch.h"
#include "map/PhotoGallery.h"
#include "ui/UiText.h"
#include "map/PhotoGalleryFiles.h"

#include <ShObjIdl.h>
#include <nlohmann/json.hpp>

#include <chrono>
#include <format>
#include <mutex>
#include <optional>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fo76mm::photos {
namespace {

std::mutex mutex;
std::unordered_map<std::string, std::filesystem::path> paths;

struct ScreenshotConfig {
    bool enabled{};
    std::filesystem::path directory;
    std::wstring prefix;
};

std::filesystem::path Utf8Path(std::string_view value)
{
    const auto count = ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), nullptr, 0);
    if (count <= 0) return {};
    std::wstring wide(static_cast<std::size_t>(count), L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, value.data(), static_cast<int>(value.size()), wide.data(), count);
    return std::filesystem::path{wide};
}

std::string Utf8(const std::filesystem::path& path)
{
    const auto& wide = path.native();
    const auto count = ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (count <= 0) return {};
    std::string result(static_cast<std::size_t>(count), '\0');
    ::WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), count, nullptr, nullptr);
    return result;
}

ScreenshotConfig CurrentConfig()
{
    ScreenshotConfig result;
    const auto* enabled = RE::GetINISetting("bScreenshotToFile:Display");
    result.enabled = !enabled || enabled->GetBinary();
    const auto* baseSetting = RE::GetINISetting("sScreenShotBaseName:Display");
    auto base = Utf8Path(baseSetting ? baseSetting->GetString() : "ScreenShot");
    if (base.empty()) base = L"ScreenShot";
    if (base.is_relative()) base = std::filesystem::current_path() / base;
    base = base.lexically_normal();
    result.directory = base.has_parent_path() ? base.parent_path() : std::filesystem::current_path();
    result.prefix = base.filename().native();
    return result;
}

bool ProviderLoaded()
{
    return ::GetModuleHandleW(L"B21_TalesFromAppalachia.dll") != nullptr;
}

std::string PhotoId(const files::Photo& photo)
{
    const auto value = files::Key(photo.path) + L"|" + std::to_wstring(photo.size) + L"|" +
        std::to_wstring(photo.modified.time_since_epoch().count());
    return std::format("{:016x}", std::hash<std::wstring>{}(value));
}

std::optional<std::filesystem::path> SteamScreenshotsDirectory()
{
    wchar_t steamPath[32768]{};
    DWORD steamBytes = sizeof(steamPath);
    if (::RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ,
            nullptr, steamPath, &steamBytes) != ERROR_SUCCESS || !steamPath[0]) return std::nullopt;
    DWORD activeUser{};
    DWORD userBytes = sizeof(activeUser);
    if (::RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"ActiveUser", RRF_RT_REG_DWORD,
            nullptr, &activeUser, &userBytes) != ERROR_SUCCESS || !activeUser) return std::nullopt;
    return files::SteamScreenshotsPath(steamPath, activeUser);
}

void AppendPhoto(nlohmann::json& photos, std::unordered_map<std::string, std::filesystem::path>& accepted,
    std::unordered_set<std::wstring>& seen, const files::Photo& photo, std::string_view provenance)
{
    const auto key = files::Key(photo.path);
    if (!seen.insert(key).second) return;
    const auto id = PhotoId(photo);
    const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
        photo.modified - std::filesystem::file_time_type::clock::now() + std::chrono::system_clock::now());
    photos.push_back({
        {"id", id}, {"name", Utf8(photo.path.filename())}, {"size", photo.size},
        {"modified", std::chrono::duration_cast<std::chrono::seconds>(systemTime.time_since_epoch()).count()},
        {"width", photo.width}, {"height", photo.height}, {"provenance", provenance}
    });
    accepted.emplace(id, photo.path);
}

void AppendSteamPhotos(nlohmann::json& photos, std::unordered_map<std::string, std::filesystem::path>& accepted,
    std::unordered_set<std::wstring>& seen)
{
    const auto directory = SteamScreenshotsDirectory();
    if (!directory) return;
    for (const auto& photo : files::ScanSteam(*directory)) AppendPhoto(photos, accepted, seen, photo, "steam");
}

void SortPhotos(nlohmann::json& photos)
{
    if (!photos.is_array()) return;
    std::vector<nlohmann::json> sorted;
    sorted.reserve(photos.size());
    for (auto& photo : photos) sorted.push_back(std::move(photo));
    std::ranges::sort(sorted, [](const nlohmann::json& left, const nlohmann::json& right) {
        const auto leftTime = left.value("modified", std::int64_t{});
        const auto rightTime = right.value("modified", std::int64_t{});
        if (leftTime != rightTime) return leftTime > rightTime;
        return left.value("name", std::string{}) > right.value("name", std::string{});
    });
    photos = std::move(sorted);
}

nlohmann::json LegacySnapshot()
{
    const auto config = CurrentConfig();
    nlohmann::json photos = nlohmann::json::array();
    std::unordered_map<std::string, std::filesystem::path> accepted;
    std::unordered_set<std::wstring> seen;
    if (config.enabled) {
        for (const auto& photo : files::Scan(config.directory, config.prefix)) AppendPhoto(photos, accepted, seen, photo, "legacy");
    }
    AppendSteamPhotos(photos, accepted, seen);
    SortPhotos(photos);
    {
        std::lock_guard lock(mutex);
        paths = std::move(accepted);
    }
    return {{"version", 1}, {"providerAvailable", true}, {"available", true},
        {"legacyProvider", true}, {"captureEnabled", config.enabled}, {"photos", std::move(photos)}};
}

std::optional<PhotoPixels> BitmapPixels(HBITMAP bitmap)
{
    BITMAP value{};
    if (!bitmap || !::GetObjectW(bitmap, sizeof(value), &value) || value.bmWidth <= 0 || value.bmHeight <= 0) return std::nullopt;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = value.bmWidth;
    info.bmiHeader.biHeight = -value.bmHeight;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    PhotoPixels pixels{value.bmWidth, value.bmHeight,
        std::vector<std::uint8_t>(static_cast<std::size_t>(value.bmWidth) * static_cast<std::size_t>(value.bmHeight) * 4)};
    const auto dc = ::GetDC(nullptr);
    const auto rows = dc ? ::GetDIBits(dc, bitmap, 0, static_cast<UINT>(value.bmHeight), pixels.rgba.data(), &info, DIB_RGB_COLORS) : 0;
    if (dc) ::ReleaseDC(nullptr, dc);
    if (rows != value.bmHeight) return std::nullopt;
    for (std::size_t i = 0; i < pixels.rgba.size(); i += 4) {
        std::swap(pixels.rgba[i], pixels.rgba[i + 2]);
        pixels.rgba[i + 3] = 0xFF;
    }
    return pixels;
}

std::optional<PhotoPixels> Decode(const std::filesystem::path& path, int width, int height)
{
    const auto initialized = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninitialize = SUCCEEDED(initialized);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) return std::nullopt;
    IShellItemImageFactory* factory = nullptr;
    const auto shellPath = std::filesystem::path{path}.make_preferred();
    const auto created = ::SHCreateItemFromParsingName(shellPath.c_str(), nullptr, IID_PPV_ARGS(&factory));
    if (FAILED(created) || !factory) {
        if (uninitialize) ::CoUninitialize();
        return std::nullopt;
    }
    HBITMAP bitmap = nullptr;
    const SIZE size{std::clamp(width, 64, 4096), std::clamp(height, 64, 4096)};
    const auto loaded = factory->GetImage(size, SIIGBF_RESIZETOFIT, &bitmap);
    factory->Release();
    if (FAILED(loaded) || !bitmap) {
        if (uninitialize) ::CoUninitialize();
        return std::nullopt;
    }
    auto pixels = BitmapPixels(bitmap);
    ::DeleteObject(bitmap);
    if (uninitialize) ::CoUninitialize();
    return pixels;
}

}

nlohmann::json Send(std::uint32_t operation)
{
    if (!ProviderLoaded()) return {};
    return Request(operation, [](Query& query) {
        const auto* messaging = F4SE::GetMessagingInterface();
        return messaging && messaging->Dispatch(kMessageType, &query, sizeof(query), "B21_TalesFromAppalachia");
    });
}

bool Available()
{
    const bool loaded = ProviderLoaded();
    if (!loaded) return false;
    const auto provider = ProbeProvider([](Query& query) {
        const auto* messaging = F4SE::GetMessagingInterface();
        return messaging && messaging->Dispatch(kMessageType, &query, sizeof(query), "B21_TalesFromAppalachia");
    });
    return ResolveAvailability(provider, loaded);
}

bool OpenPhotoMode()
{
    const auto result = Send(kOpenPhotoModeOperation);
    const bool opened = result.is_object() && result.value("opened", false);
    if (!opened) spdlog::info("photo mode: Tales refused or did not answer: {}", result.dump());
    return opened;
}

nlohmann::json Snapshot()
{
    auto result = Send(kCatalogOperation);
    if (!result.is_object()) {
        if (ProviderLoaded()) return LegacySnapshot();
        return {{"providerAvailable", false}, {"available", false}, {"photos", nlohmann::json::array()}};
    }
    result["providerAvailable"] = true;
    if (!result["available"].is_boolean() || !result["available"].get<bool>()) {
        result["available"] = false;
        result["photos"] = nlohmann::json::array();
        if (!result["error"].is_string()) result["error"] = i18n::Text("Photo catalog is temporarily unavailable.");
        result.erase("directory");
        Clear();
        return result;
    }

    const auto rootValue = result.value("directory", std::string{});
    const auto root = Utf8Path(rootValue);
    std::unordered_map<std::string, std::filesystem::path> accepted;
    std::unordered_set<std::wstring> seen;
    auto list = result.find("photos");
    nlohmann::json sanitized = nlohmann::json::array();
    if (list != result.end() && list->is_array()) {
        for (const auto& photo : *list) {
            if (!photo.is_object() || !photo["id"].is_string() || !photo["path"].is_string()) continue;
            const auto id = photo["id"].get<std::string>();
            const auto path = Utf8Path(photo["path"].get_ref<const std::string&>());
            if (id.empty() || root.empty() || !files::IsWithin(path, root)) continue;
            const auto key = files::Key(path);
            if (!seen.insert(key).second) continue;
            accepted.emplace(id, path);
            auto entry = photo;
            entry.erase("path");
            sanitized.push_back(std::move(entry));
        }
    }
    AppendSteamPhotos(sanitized, accepted, seen);
    SortPhotos(sanitized);
    result["photos"] = std::move(sanitized);
    result.erase("directory");
    {
        std::lock_guard lock(mutex);
        paths = std::move(accepted);
    }
    return result;
}

std::optional<PhotoPixels> Pixels(std::string_view id, int width, int height, std::string& error)
{
    std::filesystem::path path;
    {
        std::lock_guard lock(mutex);
        const auto found = paths.find(std::string{id});
        if (found == paths.end()) {
            error = i18n::Text("Photo is no longer available.");
            return std::nullopt;
        }
        path = found->second;
    }
    auto pixels = Decode(path, width, height);
    if (!pixels) error = i18n::Text("Image could not be decoded.");
    return pixels;
}

void Clear()
{
    std::lock_guard lock(mutex);
    paths.clear();
}

}
