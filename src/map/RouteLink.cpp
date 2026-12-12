#include "pch.h"
#include "map/RouteLink.h"

#include "map/MapBridge.h"
#include "fusionui/Tasks.h"

namespace fo76mm::routes {
    namespace {
        bool Handle(const RouteMessage& message, const char* sender) {
            if (message.magic != kMessageType || message.version != kVersion || !message.json) {
                spdlog::warn("route message from '{}' ignored: magic {:#010x} version {}", sender, message.magic, message.version);
                return false;
            }
            std::string error;
            const auto request = Parse({message.json, message.length}, error);
            if (!request) {
                spdlog::warn("route message from '{}' ignored: {}", sender, error);
                return false;
            }
            const auto& r = *request;
            if (r.op == "route") {
                if (!Store().Put(r.route)) {
                    spdlog::warn("route '{}' from '{}' ignored: {} routes already registered", r.route.id, sender, kMaxRoutes);
                    return false;
                }
                MapBridge::RequestLiveMarkers();
                return true;
            }
            if (r.op == "routeClear") {
                Store().Erase(r.route.id);
                MapBridge::RequestLiveMarkers();
                return true;
            }
            if (r.op == "pickDestination") {
                if (!message.reply) {
                    spdlog::warn("route pick {} from '{}' ignored: no reply callback", r.sequence, sender);
                    return false;
                }
                spdlog::info("route pick {} requested by '{}'", r.sequence, sender);
                // The sender may be on any thread; opening the map and every reply belong to the game thread.
                fusionui::QueueGameTask([r, reply = message.reply] {
                    MapBridge::Get().BeginDestinationPick(r.sequence, r.title, r.label, reply);
                });
                return true;
            }
            fusionui::QueueGameTask([sequence = r.sequence] { MapBridge::Get().WithdrawDestinationPick(sequence); });
            return true;
        }

        void F4SEAPI OnMessage(F4SE::MessagingInterface::Message* msg) {
            if (!msg || msg->type != kMessageType) return;
            const char* sender = msg->sender ? msg->sender : "<unknown>";
            if (!msg->data || msg->dataLen != sizeof(RouteMessage)) {
                spdlog::warn("route message from '{}' ignored: {} bytes, expected {}", sender, msg->dataLen, sizeof(RouteMessage));
                return;
            }
            // Dispatch hands over the sender's struct, so `accepted` reaches the sender.
            auto* message = static_cast<RouteMessage*>(msg->data);
            message->accepted = Handle(*message, sender) ? 1 : 0;
        }
    }

    void OnPluginMessage(void* message) { OnMessage(static_cast<F4SE::MessagingInterface::Message*>(message)); }
}
