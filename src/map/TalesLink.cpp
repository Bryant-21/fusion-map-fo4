#include "pch.h"
#include "map/TalesLink.h"

#include "map/DiscoveryTracker.h"
#include "map/MapBridge.h"

namespace fo76mm::tales {
    namespace {
        namespace contract = fusionframework::tales_map;

        void F4SEAPI OnMessage(F4SE::MessagingInterface::Message* msg) {
            if (!msg || msg->type != contract::kMessageType) return;
            // Tales sends infestations; B21_Respawn sends the respawn map and reputation.
            if (!msg->sender || (std::strcmp(msg->sender, "B21_TalesFromAppalachia") != 0 &&
                                 std::strcmp(msg->sender, "B21_Respawn") != 0)) return;
            if (!msg->data || msg->dataLen != sizeof(contract::Message)) {
                spdlog::warn("tales link: message ignored: {} bytes, expected {}", msg->dataLen, sizeof(contract::Message));
                return;
            }
            // Dispatch hands over the sender's struct, so `accepted` reaches Tales.
            auto* message = static_cast<contract::Message*>(msg->data);
            message->accepted = Handle(*message) ? 1 : 0;
        }
    }

    bool Handle(const contract::Message& message) {
        if (message.magic != contract::kMessageType || message.version != contract::kVersion || !message.json) return false;
        const std::string_view text(message.json, message.length);
        const auto data = nlohmann::json::parse(text, nullptr, false);
        if (!data.is_object() || data.value("version", 0U) != contract::kVersion) return false;
        const auto op = data.value("op", std::string{});
        auto& bridge = MapBridge::Get();
        if (op == "infestations") {
            bridge.Emit("B21TalesInfestations", text);
            return true;
        }
        if (op == "reputation") {
            bridge.Emit("B21TalesReputation", text);
            return true;
        }
        if (op == "respawnOpen")
            return bridge.BeginRespawnSelection(data.value("sequence", 0U), data.value("world", 0U),
                                                data.value("choices", nlohmann::json::array()),
                                                data.value("labels", nlohmann::json::object()), message.reply);
        if (op == "respawnClose") {
            bridge.EndRespawnSelection(data.value("sequence", 0U));
            return true;
        }
        if (op == "notice") {
            const auto notice = data.value("text", std::string{});
            bridge.Emit("B21RespawnNotice", notice);
            bridge.Emit("setMapNotice", notice);
            return true;
        }
        return false;
    }

    void OnPluginMessage(void* message) { OnMessage(static_cast<F4SE::MessagingInterface::Message*>(message)); }
}

extern "C" __declspec(dllexport) std::uint32_t FusionMap_GetMapMarkerStateV1(std::uint32_t fullFormID) {
    return static_cast<std::uint32_t>(fo76mm::DiscoveryTracker::Get().GetState(fullFormID));
}
