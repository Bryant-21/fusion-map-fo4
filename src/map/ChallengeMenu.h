#pragma once
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>

namespace fo76mm::challenges {
    inline constexpr std::uint32_t kMessageType = 0x42324351U;
    struct Query {
        std::uint32_t magic{kMessageType};
        std::uint32_t version{1};
        std::uint32_t size{40};
        std::uint32_t op{};
        std::uint32_t id{};
        void (*reply)(void*, const char*, std::uint32_t){};
        void* context{};
    };
    static_assert(sizeof(Query) == 40);

    template<class Dispatch>
    nlohmann::json Request(std::uint32_t operation, Dispatch&& dispatch, std::uint32_t id = 0) {
        nlohmann::json result;
        Query query;
        query.op = operation;
        query.id = id;
        query.context = &result;
        query.reply = [](void* context, const char* json, std::uint32_t size) {
            if (json && size) *static_cast<nlohmann::json*>(context) = nlohmann::json::parse(json, json + size, nullptr, false);
        };
        // F4SE dispatch and the reply are synchronous; neither pointer may escape.
        if (!dispatch(query) || !result.is_object() || result.value("version", nlohmann::json()) != 1) return {};
        return result;
    }

    nlohmann::json Summary();
}
