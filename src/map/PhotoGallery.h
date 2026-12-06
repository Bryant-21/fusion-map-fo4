#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fo76mm::photos {

inline constexpr std::uint32_t kMessageType = 0x42325047U;
inline constexpr std::uint32_t kStatusOperation = 0;
inline constexpr std::uint32_t kCatalogOperation = 1;
inline constexpr std::uint32_t kOpenPhotoModeOperation = 2;

struct Query {
    std::uint32_t magic{kMessageType};
    std::uint32_t version{1};
    std::uint32_t size{40};
    std::uint32_t operation{kCatalogOperation};
    std::uint32_t reserved{};
    void (*reply)(void*, const char*, std::uint32_t){};
    void* context{};
};
static_assert(sizeof(Query) == 40);

template<class Dispatch>
nlohmann::json Request(std::uint32_t operation, Dispatch&& dispatch)
{
    nlohmann::json result;
    Query query;
    query.operation = operation;
    query.context = &result;
    query.reply = [](void* context, const char* json, std::uint32_t size) {
        if (json && size) *static_cast<nlohmann::json*>(context) = nlohmann::json::parse(json, json + size, nullptr, false);
    };
    if (!dispatch(query) || !result.is_object() || result.value("version", nlohmann::json{}) != 1) return {};
    return result;
}

struct ProviderProbe {
    bool compatible{};
    bool available{};
};

inline bool ResolveAvailability(const ProviderProbe& provider, bool legacyModuleLoaded)
{
    return provider.compatible ? provider.available : legacyModuleLoaded;
}

template<class Dispatch>
ProviderProbe ProbeProvider(Dispatch&& dispatch)
{
    auto status = Request(kStatusOperation, dispatch);
    if (status.is_object() && status["available"].is_boolean()) return {true, status["available"].get<bool>()};
    const auto catalog = Request(kCatalogOperation, dispatch);
    if (catalog.is_object() && catalog["available"].is_boolean()) return {true, true};
    return {};
}

bool Available();
nlohmann::json Snapshot();
// True when Tales accepted: it opens Photo Mode as soon as the map has closed.
bool OpenPhotoMode();
struct PhotoPixels {
    int width{}, height{};
    std::vector<std::uint8_t> rgba;
};

// Fitted inside width x height as opaque RGBA; `error` says why when there is none.
std::optional<PhotoPixels> Pixels(std::string_view id, int width, int height, std::string& error);
void Clear();

}
