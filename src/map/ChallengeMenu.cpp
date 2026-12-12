#include "pch.h"
#include "map/ChallengeMenu.h"

namespace fo76mm::challenges {
namespace {
    nlohmann::json Send(std::uint32_t operation) {
        // F4SE logs an error for every message to a plugin that is not installed.
        if (!::GetModuleHandleW(L"B21_Challenges.dll")) return {};
        return Request(operation, [](Query& query) {
            const auto* messaging = F4SE::GetMessagingInterface();
            return messaging && messaging->Dispatch(kMessageType, &query, sizeof(query), "B21_Challenges");
        });
    }
}

nlohmann::json Summary() {
    auto result = Send(3);
    if (!result.is_object() || result.value("available", nlohmann::json()) != true) return {{"available", false}};
    return result;
}
}
